# Lightweight Freeze Macro v2.0

A high-performance, resource-efficient background process that provides freeze/lag macro functionality using Windows NT API for process suspension. This rewritten version features modern C++20 architecture with improved safety, maintainability, and performance.

## Features

- **Modern C++20 Architecture**: Clean separation of concerns with dedicated classes
- **RAII Resource Management**: Automatic handle cleanup prevents resource leaks
- **Thread-Safe State**: Atomic operations ensure safe concurrent access
- **Minimal Resource Usage**: No GUI, runs efficiently in background
- **Customizable Keybinds**: Configure any key for freeze/unfreeze
- **Adjustable Timing**: Configurable FPS-based timing for optimal performance  
- **Safety Features**: Auto-unfreeze to prevent disconnections with validated time ranges
- **Toggle or Hold Modes**: Choose between toggle and hold-to-freeze behavior
- **Easy Configuration**: Simple text-based configuration file with validation
- **Real-time Control**: Interactive console commands while running
- **Robust Error Handling**: Exception-safe design with graceful error recovery
- **Unicode Support**: Proper wide-string handling for international process names

## Quick Start

1. **Build the executable:**
   ```cmd
   build_freeze_macro.bat
   ```

2. **Run the program:**
   ```cmd
   freeze_macro.exe
   ```

3. **Configure settings** (optional):
   - Edit `freeze_macro_config.txt` after first run
   - Or type `config` while the program is running

## Configuration Options

All settings are stored in `freeze_macro_config.txt`:

| Setting | Default | Description |
|---------|---------|-------------|
| `freeze_key` | `0x04` (Middle Mouse) | Key to trigger freeze (hex format) |
| `max_freeze_time` | `9.0` | Auto-unfreeze after this many seconds |
| `unfreeze_duration` | `50` | Milliseconds to unfreeze for safety |
| `toggle_mode` | `false` | `true` = toggle on/off, `false` = hold to freeze |
| `freeze_outside_roblox` | `true` | Allow freezing when not focused on target |
| `take_all_processes` | `false` | Freeze all instances or just the newest |
| `target_fps` | `120` | Target FPS for timing calculations |
| `process_name` | `RobloxPlayerBeta.exe` | Target process name |

### Common Key Codes
- `0x01` = Left Mouse Button
- `0x02` = Right Mouse Button  
- `0x04` = Middle Mouse Button
- `0x20` = Spacebar
- `0x11` = Ctrl key
- `0x10` = Shift key
- See [Microsoft Virtual Key Codes](https://docs.microsoft.com/en-us/windows/win32/inputdev/virtual-key-codes) for more

## Console Commands

While running, you can type these commands:

| Command | Description |
|---------|-------------|
| `help` or `h` | Show help information |
| `status` or `s` | Display current status and configuration |
| `config` | Open configuration file for editing |
| `reload` | Reload configuration from file |
| `quit` or `q` | Exit the program |

## How It Works

### Freeze Mechanism
- Uses Windows NT `NtSuspendProcess`/`NtResumeProcess` functions
- Completely pauses the target process (all threads)
- Preserves game state perfectly when unfrozen

### Safety Features
- **Auto-unfreeze**: Prevents disconnection by briefly unfreezing after `max_freeze_time`
- **Clean exit**: Automatically unfreezes process when program closes
- **Process detection**: Only operates when target process is found

### Performance
- **Low CPU**: Checks for input at configurable FPS rate
- **Minimal memory**: No GUI libraries, simple data structures
- **Background operation**: Runs without interfering with other applications

## Build Requirements

Choose one of these compilers:

- **Visual Studio** (recommended)
  - Install "Desktop development with C++" workload
  - Includes MSVC compiler and Windows SDK

- **MinGW-w64** or **MSYS2**
  - Provides g++ compiler for Windows
  - Download from [msys2.org](https://www.msys2.org/)

- **LLVM/Clang**
  - Cross-platform C++ compiler
  - Download from [llvm.org](https://llvm.org/)

## Troubleshooting

### "No suitable C++ compiler found"
- Install Visual Studio with C++ tools, MinGW-w64, or LLVM/Clang
- Make sure the compiler is in your system PATH

### "Process not found"
- Check that `process_name` in config matches your target exactly
- For non-Roblox games, update the process name in config

### "Freeze not working"
- Run as Administrator if target process requires elevated privileges
- Verify the freeze key code is correct in the config file
- Check that `freeze_outside_roblox` setting matches your usage

### High CPU usage
- Increase `target_fps` value to reduce polling frequency
- Values between 60-120 FPS are recommended

## Comparison with Full Spencer Macro

| Feature | Full Spencer Macro | Lightweight Freeze |
|---------|-------------------|-------------------|
| **Resource Usage** | High (GUI + features) | Minimal (background only) |
| **Freeze Macro** | ✅ Full featured | ✅ Full featured |
| **Other Macros** | ✅ 15+ macro types | ❌ Freeze only |
| **GUI** | ✅ Full interface | ❌ Console only |
| **Configuration** | ✅ Visual settings | ✅ Text file |
| **Memory Usage** | ~50-100MB | ~2-5MB |
| **Startup Time** | 3-5 seconds | <1 second |

## Technical Details

- **Language**: C++20 with modern features (concepts, ranges, std::optional, std::span)
- **Dependencies**: Windows API, NT API
- **Architecture**: Object-oriented with separation of concerns
  - `Config`: Configuration data with validation
  - `ScopedHandle`: RAII wrapper for Windows HANDLE
  - `ProcessSuspender`: NT API function wrappers
  - `ProcessManager`: Process discovery and management
  - `InputHandler`: Keyboard input detection
  - `AppState`: Thread-safe application state
  - `ConfigFileHandler`: Configuration persistence
  - `ConsoleUI`: User interface output
  - `FreezeMacroApp`: Main application orchestrator
- **Thread Safety**: Atomic operations with proper memory ordering
- **Resource Management**: RAII pattern ensures no handle leaks
- **Config Format**: Simple key=value text format with validation
- **Binary Size**: ~100-150KB (optimized release build)
- **Memory Usage**: ~2-5MB typical

## Key Improvements Over v1.0

### Architecture
- **Before**: Monolithic main() function with global variables
- **After**: Modular class-based design with clear responsibilities

### Resource Management
- **Before**: Manual handle cleanup, potential for leaks
- **After**: RAII wrappers ensure automatic cleanup in all cases

### Type Safety
- **Before**: Raw function pointers, manual type casts
- **After**: Type-safe wrappers with error handling

### Configuration
- **Before**: No validation, arbitrary values accepted
- **After**: Automatic clamping to safe ranges, validation on load

### Unicode Support
- **Before**: ANSI-only process name matching
- **After**: Wide-character support for international process names

### Error Handling
- **Before**: Minimal error checking
- **After**: Exception-safe design with graceful degradation

### Code Quality
- **Before**: Global state, tight coupling
- **After**: Encapsulated state, loose coupling, testable components

## License

This lightweight version maintains the same license as the original Spencer Macro Utilities project.

## Credits

- Based on Spencer Macro Utilities by Spencer0187
- Freeze functionality derived from [craftwar/suspend](https://github.com/craftwar/suspend)
- Optimized for minimal resource usage and background operation
