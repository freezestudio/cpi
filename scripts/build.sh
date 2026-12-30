#!/bin/bash
# Build script for pith-c

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_DIR="${PROJECT_DIR}/build"

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m' # No Color

echo -e "${YELLOW}Building pith-c${NC}"

# Check for CMake
if ! command -v cmake &> /dev/null; then
    echo -e "${RED}Error: CMake is required but not installed.${NC}"
    echo "Install it with:"
    echo "  Ubuntu/Debian: sudo apt-get install cmake"
    echo "  macOS: brew install cmake"
    exit 1
fi

# Check for C compiler
if ! command -v gcc &> /dev/null; then
    echo -e "${RED}Error: GCC is required but not installed.${NC}"
    exit 1
fi

# Create build directory
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR"

# Configure
echo -e "${GREEN}Configuring...${NC}"
cmake "$PROJECT_DIR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DPITH_BUILD_TESTS=ON \
    -DPITH_BUILD_EXAMPLES=ON \
    -DPITH_WARNINGS_AS_ERRORS=OFF \
    -DCMAKE_INSTALL_PREFIX="${PROJECT_DIR}/install"

# Build
echo -e "${GREEN}Building...${NC}"
cmake --build . -j$(nproc)

# Run tests
echo -e "${GREEN}Running tests...${NC}"
ctest --output-on-failure

# Install (optional)
echo -e "${YELLOW}Do you want to install? (y/N)${NC}"
read -r answer
if [[ "$answer" =~ ^[Yy]$ ]]; then
    echo -e "${GREEN}Installing...${NC}"
    make install
fi

echo -e "${GREEN}Build complete!${NC}"
echo "Binary: $BUILD_DIR/pith"
echo "Tests: $BUILD_DIR/tests/"
