#!/bin/bash
# Test script for pith-c

set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
PROJECT_DIR="$(dirname "$SCRIPT_DIR")"
BUILD_DIR="${PROJECT_DIR}/build"

# Colors
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
NC='\033[0m'

echo -e "${YELLOW}Running pith-c tests...${NC}"

# Check if build directory exists
if [ ! -d "$BUILD_DIR" ]; then
    echo -e "${RED}Error: Build directory not found. Please build first.${NC}"
    echo "Run: cmake -S ${PROJECT_DIR} -B ${BUILD_DIR}"
    echo "      cmake --build ${BUILD_DIR}"
    exit 1
fi

# Run ctest
cd "$BUILD_DIR"

# Run with verbose output
echo -e "${YELLOW}Running tests with verbose output...${NC}"
ctest -V --output-on-failure

echo -e "${GREEN}All tests passed!${NC}"
