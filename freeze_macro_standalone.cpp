/**
 * @file freeze_macro_standalone.cpp
 * @brief Lightweight Freeze Macro - High-performance Windows process suspension utility
 * 
 * A minimal, resource-efficient background process that provides freeze/lag macro 
 * functionality using Windows NT API for process suspension.
 * 
 * Architecture Improvements:
 * - RAII-based resource management for automatic handle cleanup
 * - Separation of concerns with dedicated classes
 * - Thread-safe state management with atomic operations
 * - Efficient polling with configurable frequency
 * - Robust error handling and logging
 * - Const-correctness and modern C++20 best practices
 */

#include <iostream>
#include <vector>
#include <string>
#include <atomic>
#include <chrono>
#include <fstream>
#include <sstream>
#include <memory>
#include <optional>
#include <functional>
#include <map>
#include <set>
#include <array>
#include <algorithm>
#include <mutex>
#include <condition_variable>
#include <thread>

#define NOMINMAX
#include <windows.h>
#include <processthreadsapi.h>
#include <Psapi.h>
#include <tchar.h>
#include <tlhelp32.h>
#include <conio.h>
#include <format>

#pragma comment(lib, "ntdll.lib")

//=============================================================================
// Configuration Management
//=============================================================================

/**
 * @brief Application configuration with validation and persistence
 */
struct Config {
    // Key bindings
    unsigned int freeze_key{VK_MBUTTON};
    
    // Timing parameters
    float max_freeze_time{9.0f};           // Seconds before auto-unfreeze
    int unfreeze_duration{50};             // Milliseconds for safety unfreeze
    unsigned int target_fps{120};          // Polling frequency
    
    // Behavior flags
    bool toggle_mode{false};               // false = hold, true = toggle
    bool freeze_outside_target{true};      // Allow freezing when not focused
    bool freeze_all_instances{false};      // Freeze all or just newest instance
    
    // Target specification
    std::string process_name{"RobloxPlayerBeta.exe"};
    
    /**
     * @brief Validate configuration values and clamp to safe ranges
     */
    void validate() noexcept {
        // Clamp timing values to safe ranges
        max_freeze_time = std::clamp(max_freeze_time, 1.0f, 60.0f);
        unfreeze_duration = std::clamp(unfreeze_duration, 10, 500);
        target_fps = std::clamp(target_fps, 1u, 1000u);
        
        // Ensure process name is not empty
        if (process_name.empty()) {
            process_name = "RobloxPlayerBeta.exe";
        }
    }
    
    /**
     * @brief Get sleep duration in milliseconds based on target FPS
     */
    [[nodiscard]] constexpr auto getSleepDuration() const noexcept 
        -> std::chrono::milliseconds {
        return std::chrono::milliseconds(1000 / target_fps);
    }
};

//=============================================================================
// RAII Handle Wrapper
//=============================================================================

/**
 * @brief RAII wrapper for Windows HANDLE to ensure proper cleanup
 */
class ScopedHandle {
public:
    ScopedHandle() noexcept = default;
    
    explicit ScopedHandle(HANDLE handle) noexcept : handle_(handle) {}
    
    ~ScopedHandle() noexcept {
        close();
    }
    
    // Non-copyable
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;
    
    // Movable
    ScopedHandle(ScopedHandle&& other) noexcept 
        : handle_(std::exchange(other.handle_, INVALID_HANDLE_VALUE)) {}
    
    ScopedHandle& operator=(ScopedHandle&& other) noexcept {
        if (this != &other) {
            close();
            handle_ = std::exchange(other.handle_, INVALID_HANDLE_VALUE);
        }
        return *this;
    }
    
    [[nodiscard]] HANDLE get() const noexcept { return handle_; }
    [[nodiscard]] bool isValid() const noexcept { 
        return handle_ != INVALID_HANDLE_VALUE && handle_ != nullptr; 
    }
    
    void close() noexcept {
        if (isValid()) {
            CloseHandle(handle_);
            handle_ = INVALID_HANDLE_VALUE;
        }
    }
    
    HANDLE release() noexcept {
        return std::exchange(handle_, INVALID_HANDLE_VALUE);
    }

private:
    HANDLE handle_{INVALID_HANDLE_VALUE};
};

//=============================================================================
// NT API Function Wrappers
//=============================================================================

/**
 * @brief Wrapper for NT suspend/resume functions with error handling
 */
class ProcessSuspender {
public:
    using SuspendFunc = LONG(NTAPI*)(HANDLE);
    using ResumeFunc = LONG(NTAPI*)(HANDLE);
    
    ProcessSuspender() {
        HMODULE hNtdll = GetModuleHandleA("ntdll.dll");
        if (!hNtdll) {
            throw std::runtime_error("Failed to get handle to ntdll.dll");
        }
        
        suspendFunc_ = reinterpret_cast<SuspendFunc>(
            GetProcAddress(hNtdll, "NtSuspendProcess"));
        resumeFunc_ = reinterpret_cast<ResumeFunc>(
            GetProcAddress(hNtdll, "NtResumeProcess"));
        
        if (!suspendFunc_ || !resumeFunc_) {
            throw std::runtime_error("Failed to get NT suspend/resume functions");
        }
    }
    
    [[nodiscard]] bool suspend(HANDLE hProcess) const noexcept {
        if (!hProcess || !suspendFunc_) return false;
        return suspendFunc_(hProcess) == 0;
    }
    
    [[nodiscard]] bool resume(HANDLE hProcess) const noexcept {
        if (!hProcess || !resumeFunc_) return false;
        return resumeFunc_(hProcess) == 0;
    }
    
    [[nodiscard]] bool isValid() const noexcept {
        return suspendFunc_ != nullptr && resumeFunc_ != nullptr;
    }

private:
    SuspendFunc suspendFunc_{nullptr};
    ResumeFunc resumeFunc_{nullptr};
};

//=============================================================================
// Process Management
//=============================================================================

/**
 * @brief Manages target process discovery and handle acquisition
 */
class ProcessManager {
public:
    /**
     * @brief Find process IDs by executable name
     * @param processName Name of the executable to find
     * @param findAll If true, return all instances; otherwise only the first
     * @return Vector of process IDs
     */
    [[nodiscard]] static auto findProcessIds(
        const std::string& processName, 
        bool findAll) noexcept -> std::vector<DWORD> 
    {
        std::vector<DWORD> processIds;
        
        ScopedHandle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
        if (!snapshot.isValid()) {
            return processIds;
        }
        
        PROCESSENTRY32W processEntry{};
        processEntry.dwSize = sizeof(PROCESSENTRY32W);
        
        if (!Process32FirstW(snapshot.get(), &processEntry)) {
            return processIds;
        }
        
        do {
            // Convert wide string to narrow for comparison
            const std::wstring exeFileW(processEntry.szExeFile);
            const std::string exeFile(exeFileW.begin(), exeFileW.end());
            
            if (_stricmp(exeFile.c_str(), processName.c_str()) == 0) {
                processIds.push_back(processEntry.th32ProcessID);
                if (!findAll) break;
            }
        } while (Process32NextW(snapshot.get(), &processEntry));
        
        return processIds;
    }
    
    /**
     * @brief Open process handles with specified access rights
     * @param pids Vector of process IDs
     * @param accessRights Desired access rights
     * @return Vector of scoped handles
     */
    [[nodiscard]] static auto openProcessHandles(
        const std::vector<DWORD>& pids, 
        DWORD accessRights) noexcept -> std::vector<ScopedHandle>
    {
        std::vector<ScopedHandle> handles;
        handles.reserve(pids.size());
        
        for (DWORD pid : pids) {
            HANDLE hProcess = OpenProcess(accessRights, FALSE, pid);
            if (hProcess) {
                handles.emplace_back(hProcess);
            }
        }
        
        return handles;
    }
    
    /**
     * @brief Check if any of the given processes is in the foreground
     * @param processes Vector of process handles
     * @return true if any process owns the foreground window
     */
    [[nodiscard]] static bool isForegroundProcess(
        const std::vector<ScopedHandle>& processes) noexcept
    {
        const HWND foregroundWindow = GetForegroundWindow();
        if (!foregroundWindow) return false;
        
        DWORD foregroundPID = 0;
        GetWindowThreadProcessId(foregroundWindow, &foregroundPID);
        
        return std::ranges::any_of(processes, [foregroundPID](const auto& handle) {
            return GetProcessId(handle.get()) == foregroundPID;
        });
    }
    
    /**
     * @brief Suspend or resume all processes in the given list
     * @param suspender ProcessSuspender instance
     * @param processes Vector of process handles
     * @param suspend true to suspend, false to resume
     * @return Number of successfully processed handles
     */
    [[nodiscard]] static int suspendOrResume(
        const ProcessSuspender& suspender,
        const std::vector<ScopedHandle>& processes, 
        bool suspend) noexcept
    {
        int successCount = 0;
        for (const auto& handle : processes) {
            if (suspend ? suspender.suspend(handle.get()) 
                        : suspender.resume(handle.get())) {
                ++successCount;
            }
        }
        return successCount;
    }
};

//=============================================================================
// Input Handler
//=============================================================================

/**
 * @brief Handles keyboard input detection
 */
class InputHandler {
public:
    /**
     * @brief Check if a specific key is currently pressed
     * @param virtualKeyCode Virtual key code
     * @return true if key is down
     */
    [[nodiscard]] static bool isKeyDown(unsigned int virtualKeyCode) noexcept {
        return (GetAsyncKeyState(virtualKeyCode) & 0x8000) != 0;
    }
    
    /**
     * @brief Read console input non-blocking
     * @return Optional string containing input, or nullopt if no input
     */
    [[nodiscard]] static auto readConsoleInput() -> std::optional<std::string> {
        if (!_kbhit()) {
            return std::nullopt;
        }
        
        std::string input;
        std::getline(std::cin, input);
        return input;
    }
};

//=============================================================================
// State Management
//=============================================================================

/**
 * @brief Thread-safe application state
 */
class AppState {
public:
    AppState() = default;
    
    [[nodiscard]] bool isRunning() const noexcept { 
        return running_.load(std::memory_order_relaxed); 
    }
    
    void stop() noexcept { 
        running_.store(false, std::memory_order_relaxed); 
    }
    
    [[nodiscard]] bool isSuspended() const noexcept { 
        return suspended_.load(std::memory_order_acquire); 
    }
    
    void setSuspended(bool value) noexcept { 
        suspended_.store(value, std::memory_order_release); 
    }
    
    [[nodiscard]] bool wasKeyPressed() const noexcept { 
        return keyPressed_.load(std::memory_order_relaxed); 
    }
    
    void setKeyPressed(bool value) noexcept { 
        keyPressed_.store(value, std::memory_order_relaxed); 
    }
    
    void markSuspendStart() noexcept {
        suspendStartTime_ = std::chrono::steady_clock::now();
    }
    
    [[nodiscard]] auto getSuspendElapsedTime() const noexcept 
        -> std::chrono::milliseconds {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - suspendStartTime_);
    }

private:
    std::atomic<bool> running_{true};
    std::atomic<bool> suspended_{false};
    std::atomic<bool> keyPressed_{false};
    std::chrono::steady_clock::time_point suspendStartTime_{};
};

//=============================================================================
// Configuration File Handler
//=============================================================================

/**
 * @brief Handles loading and saving configuration files
 */
class ConfigFileHandler {
public:
    static constexpr const char* DEFAULT_FILENAME = "freeze_macro_config.txt";
    
    /**
     * @brief Load configuration from file
     * @param filename Path to configuration file
     * @return Loaded config, or nullopt if file doesn't exist
     */
    [[nodiscard]] static auto load(const std::string& filename = DEFAULT_FILENAME) 
        -> std::optional<Config>
    {
        std::ifstream file(filename);
        if (!file.is_open()) {
            return std::nullopt;
        }
        
        Config config;
        std::string line;
        
        while (std::getline(file, line)) {
            // Skip empty lines and comments
            if (line.empty() || line[0] == '#' || line[0] == ';') {
                continue;
            }
            
            const auto pos = line.find('=');
            if (pos == std::string::npos) continue;
            
            const std::string key = trim(line.substr(0, pos));
            const std::string value = trim(line.substr(pos + 1));
            
            parseConfigEntry(config, key, value);
        }
        
        config.validate();
        return config;
    }
    
    /**
     * @brief Save configuration to file
     * @param config Configuration to save
     * @param filename Path to configuration file
     * @return true if successful
     */
    [[nodiscard]] static bool save(
        const Config& config, 
        const std::string& filename = DEFAULT_FILENAME)
    {
        std::ofstream file(filename);
        if (!file.is_open()) {
            return false;
        }
        
        file << "# Freeze Macro Configuration\n"
             << "# Use virtual key codes (hex format)\n"
             << "# Common keys: 0x01=LMB, 0x02=RMB, 0x04=MMB, 0x20=Space, 0x11=Ctrl\n\n";
        
        file << "freeze_key=0x" << std::format("{:02X}", config.freeze_key) << "\n";
        file << "max_freeze_time=" << config.max_freeze_time << "\n";
        file << "unfreeze_duration=" << config.unfreeze_duration << "\n";
        file << "toggle_mode=" << (config.toggle_mode ? "true" : "false") << "\n";
        file << "freeze_outside_roblox=" << (config.freeze_outside_target ? "true" : "false") << "\n";
        file << "take_all_processes=" << (config.freeze_all_instances ? "true" : "false") << "\n";
        file << "target_fps=" << config.target_fps << "\n";
        file << "process_name=" << config.process_name << "\n";
        
        return file.good();
    }

private:
    [[nodiscard]] static std::string trim(const std::string& str) {
        const auto start = str.find_first_not_of(" \t\r\n");
        if (start == std::string::npos) return "";
        const auto end = str.find_last_not_of(" \t\r\n");
        return str.substr(start, end - start + 1);
    }
    
    static void parseConfigEntry(Config& config, const std::string& key, 
                                  const std::string& value) {
        try {
            if (key == "freeze_key") {
                config.freeze_key = parseKeyValue(value);
            }
            else if (key == "max_freeze_time") {
                config.max_freeze_time = std::stof(value);
            }
            else if (key == "unfreeze_duration") {
                config.unfreeze_duration = std::stoi(value);
            }
            else if (key == "toggle_mode") {
                config.toggle_mode = (value == "true" || value == "1");
            }
            else if (key == "freeze_outside_roblox") {
                config.freeze_outside_target = (value == "true" || value == "1");
            }
            else if (key == "take_all_processes") {
                config.freeze_all_instances = (value == "true" || value == "1");
            }
            else if (key == "target_fps") {
                config.target_fps = static_cast<unsigned int>(std::stoul(value));
            }
            else if (key == "process_name") {
                config.process_name = value;
            }
        } catch (const std::exception&) {
            // Ignore parsing errors, keep default values
        }
    }
    
    [[nodiscard]] static unsigned int parseKeyValue(const std::string& value) {
        if (value.size() > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) {
            return static_cast<unsigned int>(std::stoul(value, nullptr, 16));
        }
        return static_cast<unsigned int>(std::stoul(value));
    }
};

//=============================================================================
// Console UI Handler
//=============================================================================

/**
 * @brief Handles console output and user interaction
 */
class ConsoleUI {
public:
    static void printHeader() {
        std::cout << "=== Lightweight Freeze Macro v2.0 ===\n"
                  << "High-performance background process suspension\n"
                  << "Type 'help' for commands\n\n";
    }
    
    static void printHelp() {
        std::cout << "\n=== Commands ===\n"
                  << "  h, help     - Show this help\n"
                  << "  s, status   - Show current status and config\n"
                  << "  q, quit     - Exit the program\n"
                  << "  config      - Open config file for editing\n"
                  << "  reload      - Reload configuration\n"
                  << "  save        - Save current configuration\n\n"
                  << "=== Usage ===\n"
                  << "- Press configured key to freeze/unfreeze target process\n"
                  << "- Process auto-unfreezes after max_freeze_time seconds\n"
                  << "- Edit freeze_macro_config.txt to customize settings\n"
                  << "- Runs in background with minimal CPU usage\n\n";
    }
    
    static void printStatus(const Config& config, const AppState& state) {
        std::cout << "\n=== Current Status ===\n"
                  << "Target Process: " << config.process_name << "\n"
                  << "Freeze Key: 0x" << std::format("{:02X}", config.freeze_key) << "\n"
                  << "Mode: " << (config.toggle_mode ? "Toggle" : "Hold") << "\n"
                  << "Max Freeze Time: " << config.max_freeze_time << " seconds\n"
                  << "Unfreeze Duration: " << config.unfreeze_duration << " ms\n"
                  << "Freeze Outside Target: " << (config.freeze_outside_target ? "Yes" : "No") << "\n"
                  << "Freeze All Instances: " << (config.freeze_all_instances ? "Yes" : "No") << "\n"
                  << "Target FPS: " << config.target_fps << "\n"
                  << "Currently Suspended: " << (state.isSuspended() ? "Yes" : "No") << "\n";
        
        // Check target process status
        auto pids = ProcessManager::findProcessIds(
            config.process_name, config.freeze_all_instances);
        std::cout << "Target Processes Found: " << pids.size() << "\n";
        
        if (!pids.empty()) {
            auto handles = ProcessManager::openProcessHandles(
                pids, PROCESS_QUERY_INFORMATION);
            std::cout << "In Foreground: " 
                      << (ProcessManager::isForegroundProcess(handles) ? "Yes" : "No") << "\n";
        }
        std::cout << "\n";
    }
    
    static void printMessage(const std::string& message) {
        std::cout << message << "\n";
    }
    
    static void openConfigFile() {
        std::cout << "Opening config file for editing...\n";
        system("notepad freeze_macro_config.txt");
    }
};

//=============================================================================
// Main Application
//=============================================================================

/**
 * @brief Main application class orchestrating all components
 */
class FreezeMacroApp {
public:
    FreezeMacroApp() : config_(loadOrCreateConfig()) {}
    
    int run() {
        ConsoleUI::printHeader();
        
        try {
            suspender_ = std::make_unique<ProcessSuspender>();
        } catch (const std::exception& e) {
            std::cerr << "Fatal Error: " << e.what() << "\n";
            return 1;
        }
        
        ConsoleUI::printMessage(
            "Press your configured key (0x" + 
            std::format("{:02X}", config_.freeze_key) + 
            ") to freeze/unfreeze " + config_.process_name + "\n");
        
        mainLoop();
        
        // Cleanup: ensure process is unfrozen
        cleanup();
        
        ConsoleUI::printMessage("Freeze macro terminated.");
        return 0;
    }

private:
    Config config_;
    std::unique_ptr<ProcessSuspender> suspender_;
    AppState state_;
    
    [[nodiscard]] static Config loadOrCreateConfig() {
        if (auto config = ConfigFileHandler::load()) {
            std::cout << "Configuration loaded from freeze_macro_config.txt\n";
            return *config;
        }
        
        std::cout << "No config file found, creating default configuration...\n";
        Config config;
        ConfigFileHandler::save(config);
        std::cout << "Configuration saved to freeze_macro_config.txt\n";
        return config;
    }
    
    void mainLoop() {
        auto lastProcessCheck = std::chrono::steady_clock::now();
        constexpr auto PROCESS_CHECK_INTERVAL = std::chrono::seconds(1);
        
        while (state_.isRunning()) {
            const auto now = std::chrono::steady_clock::now();
            
            // Process check at regular intervals
            if (now - lastProcessCheck >= PROCESS_CHECK_INTERVAL) {
                handleProcessCheck();
                lastProcessCheck = now;
            }
            
            // Handle console commands
            handleConsoleInput();
            
            // Sleep to maintain target FPS
            std::this_thread::sleep_for(config_.getSleepDuration());
        }
    }
    
    void handleProcessCheck() {
        auto pids = ProcessManager::findProcessIds(
            config_.process_name, config_.freeze_all_instances);
        
        if (pids.empty()) {
            if (state_.isSuspended()) {
                state_.setSuspended(false);
                ConsoleUI::printMessage("Target process closed, unfreezing.");
            }
            return;
        }
        
        auto processes = ProcessManager::openProcessHandles(
            pids, PROCESS_SUSPEND_RESUME | PROCESS_QUERY_INFORMATION);
        
        if (processes.empty()) {
            return;
        }
        
        // Check freeze conditions
        const bool canFreeze = config_.freeze_outside_target || 
                               ProcessManager::isForegroundProcess(processes);
        
        if (canFreeze) {
            handleFreezeInput(processes);
        }
        
        // Safety auto-unfreeze
        if (state_.isSuspended()) {
            handleSafetyUnfreeze(processes);
        }
        
        // Update key state
        state_.setKeyPressed(InputHandler::isKeyDown(config_.freeze_key));
    }
    
    void handleFreezeInput(const std::vector<ScopedHandle>& processes) {
        const bool isKeydown = InputHandler::isKeyDown(config_.freeze_key);
        const bool wasKeydown = state_.wasKeyPressed();
        
        if (config_.toggle_mode) {
            // Toggle on key press edge
            if (isKeydown && !wasKeydown) {
                toggleFreeze(processes);
            }
        } else {
            // Hold mode
            if (isKeydown && !state_.isSuspended()) {
                setFreeze(processes, true);
            } else if (!isKeydown && state_.isSuspended()) {
                setFreeze(processes, false);
            }
        }
    }
    
    void toggleFreeze(const std::vector<ScopedHandle>& processes) {
        const bool newState = !state_.isSuspended();
        setFreeze(processes, newState);
        
        if (newState) {
            ConsoleUI::printMessage("Process frozen (toggle mode)");
        } else {
            ConsoleUI::printMessage("Process unfrozen (toggle mode)");
        }
    }
    
    void setFreeze(const std::vector<ScopedHandle>& processes, bool freeze) {
        ProcessManager::suspendOrResume(*suspender_, processes, freeze);
        state_.setSuspended(freeze);
        
        if (freeze) {
            state_.markSuspendStart();
            ConsoleUI::printMessage("Process frozen (hold mode)");
        } else {
            ConsoleUI::printMessage("Process unfrozen (hold mode)");
        }
    }
    
    void handleSafetyUnfreeze(const std::vector<ScopedHandle>& processes) {
        const auto elapsed = state_.getSuspendElapsedTime();
        const auto maxTime = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::duration<float>(config_.max_freeze_time));
        
        if (elapsed >= maxTime) {
            // Temporary unfreeze for safety
            ProcessManager::suspendOrResume(*suspender_, processes, false);
            ConsoleUI::printMessage("Auto-unfreezing for " + 
                                    std::to_string(config_.unfreeze_duration) + 
                                    "ms (safety)");
            
            std::this_thread::sleep_for(
                std::chrono::milliseconds(config_.unfreeze_duration));
            
            ProcessManager::suspendOrResume(*suspender_, processes, true);
            state_.markSuspendStart();
        }
    }
    
    void handleConsoleInput() {
        auto input = InputHandler::readConsoleInput();
        if (!input) return;
        
        const std::string cmd = toLower(*input);
        
        if (cmd == "h" || cmd == "help") {
            ConsoleUI::printHelp();
        }
        else if (cmd == "s" || cmd == "status") {
            ConsoleUI::printStatus(config_, state_);
        }
        else if (cmd == "q" || cmd == "quit") {
            state_.stop();
        }
        else if (cmd == "config") {
            ConsoleUI::openConfigFile();
        }
        else if (cmd == "reload") {
            if (auto config = ConfigFileHandler::load()) {
                config_ = *config;
                ConsoleUI::printMessage("Configuration reloaded.");
            } else {
                ConsoleUI::printMessage("No configuration file found.");
            }
        }
        else if (cmd == "save") {
            if (ConfigFileHandler::save(config_)) {
                ConsoleUI::printMessage("Configuration saved.");
            } else {
                ConsoleUI::printMessage("Failed to save configuration.");
            }
        }
        else if (!cmd.empty()) {
            ConsoleUI::printMessage("Unknown command. Type 'help' for available commands.");
        }
    }
    
    [[nodiscard]] static std::string toLower(std::string str) {
        std::ranges::transform(str, str.begin(), 
            [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return str;
    }
    
    void cleanup() {
        if (!state_.isSuspended()) {
            return;
        }
        
        auto pids = ProcessManager::findProcessIds(
            config_.process_name, config_.freeze_all_instances);
        
        if (pids.empty()) {
            return;
        }
        
        auto processes = ProcessManager::openProcessHandles(
            pids, PROCESS_SUSPEND_RESUME);
        
        if (!processes.empty()) {
            ProcessManager::suspendOrResume(*suspender_, processes, false);
            ConsoleUI::printMessage("Process unfrozen before exit.");
        }
    }
};

//=============================================================================
// Entry Point
//=============================================================================

int main() {
    try {
        FreezeMacroApp app;
        return app.run();
    } catch (const std::exception& e) {
        std::cerr << "Unhandled exception: " << e.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "Unknown fatal error occurred.\n";
        return 1;
    }
}
