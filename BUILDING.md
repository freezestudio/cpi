# Building Pith-C

## Requirements

- **C Compiler**: GCC 7+ or Clang 3.3+ (C11 compatible)
- **CMake**: 3.16+
- **libcurl**: 8.x or later
- **OpenSSL**: For TLS support
- **PkgConfig**: For dependency discovery

## Quick Build

```bash
# Configure
cmake -S . -B build

# Build
cmake --build build -j

# Run tests
ctest --test-dir build

# Run pith
./build/pith
```

## Platform-Specific Instructions

### Linux

```bash
# Install dependencies (Ubuntu/Debian)
sudo apt-get install cmake gcc libcurl4-openssl-dev pkg-config

# Build
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
sudo make install
```

### macOS

```bash
# Install dependencies (via Homebrew)
brew install cmake curl openssl pkg-config

# Build
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(sysctl -n hw.ncpu)
make install
```

### Windows (MSVC)

```powershell
# Install dependencies (via vcpkg or winget)
winget install Kitware.CMake
winget install curl.curl
# vcpkg install libcurl openssl

# Build
mkdir build && cd build
cmake .. -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build . --config Release
```

## Build Options

```bash
# Debug build with sanitizers
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug \
  -DPITH_ENABLE_SANITIZERS=ON

# Build without tests
cmake -S . -B build -DPITH_BUILD_TESTS=OFF

# Build only the JSON component
cmake -S . -B build-json -DCPI_BUILD_PITH_C=OFF

# Treat warnings as errors
cmake -S . -B build -DPITH_WARNINGS_AS_ERRORS=ON

# Disable tests
cmake -S . -B build -DBUILD_TESTING=OFF
```

## Running Tests

```bash
# Run all tests
ctest --test-dir build

# Run specific test
ctest --test-dir build --output-on-failure -R '^agent$'

# Run with verbose output
ctest --test-dir build -V
```

## Installation

```bash
# Install to system location
sudo make install

# Install to custom location
cmake -S . -B build -DCMAKE_INSTALL_PREFIX=/custom/path
make install

# Verify installation
pith --version
```

## Development Build

For development with debug symbols and verbose logging:

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=Debug \
  -DPITH_DEBUG_LOG=ON \
  -DPITH_ENABLE_SANITIZERS=ON

cmake --build build

# Run with debug logging
./build/pith -d "your prompt"
```

## Cross-Compilation

### Linux for ARM64

```bash
# Install cross-compiler
sudo apt-get install gcc-aarch64-linux-gnu libcurl4-openssl-dev:arm64

# Configure
CMAKE_C_COMPILER=aarch64-linux-gnu-gcc \
cmake -S . -B build

# Build
cmake --build build
```

### Windows for Linux

```bash
# Requires WSL or similar
cmake -S . -B build -G Ninja -DCMAKE_SYSTEM_NAME=Linux
cmake --build build
```

## CI/CD

Example GitHub Actions workflow:

```yaml
name: CI

on: [push, pull_request]

jobs:
  build:
    runs-on: ${{ matrix.os }}
    strategy:
      matrix:
        os: [ubuntu-latest, macos-latest, windows-latest]
        compiler: [gcc, clang]

    steps:
      - uses: actions/checkout@v4
      
      - name: Install dependencies
        run: |
          if [ "${{ runner.os }}" == "Ubuntu" ]; then
            sudo apt-get update && sudo apt-get install -y \
              cmake gcc libcurl4-openssl-dev pkg-config
          elif [ "${{ runner.os }}" == "macOS" ]; then
            brew install cmake curl openssl pkg-config
          fi
      
      - name: Build
        run: |
          cmake -S . -B build
          cmake --build build -j
      
      - name: Test
        run: ctest --test-dir build --output-on-failure
```

## Troubleshooting

### CMake Configuration Fails

```bash
# Clear cache and reconfigure
rm -rf build/CMakeCache.txt
rm -rf build/CMakeFiles
cmake -S . -B build
```

### libcurl Version Too Old

```bash
# Upgrade libcurl
sudo apt-get update && sudo apt-get install --only-upgrade libcurl4-openssl-dev

# Or use CMake to find another version
cmake -S . -B build -DCURL_ROOT=/path/to/new/libcurl
```

### Linker Errors

```bash
# Ensure all dependencies are found
cmake -S . -B build -DCMAKE_VERBOSE_MAKEFILE=ON
```

## Performance

For release builds with optimizations:

```bash
cmake -S . -B build \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_FLAGS="-O3 -DNDEBUG"

cmake --build build
```

## Code Quality

```bash
# Run clang-tidy (if available)
clang-tidy build/src/*.o

# Run cpplint
cpplint --recursive build/
```
