# Contributing to Pith-C

Thank you for your interest in contributing to Pith-C! This document outlines the contribution process and guidelines.

## Getting Started

### Development Environment

1. **Clone the repository**
   ```bash
   git clone https://github.com/freezestudio/pith-c.git
   cd <project-directory>
   ```

2. **Set up your environment**
   ```bash
   # Install dependencies
   # Ubuntu/Debian
   sudo apt-get install cmake gcc libcurl4-openssl-dev pkg-config

   # macOS
   brew install cmake curl openssl pkg-config
   ```

3. **Create a development build**
   ```bash
   cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
   cmake --build build -j
   ```

## Code Style

### C Coding Standards

- **Standard**: C11 (use C23 when available)
- **Style**: [clang-format](https://clang.llvm.org/docs/ClangFormat.html)
- **Documentation**: Doxygen-style comments

### File Organization

```
.
├── include/pith/           # Public headers
│   ├── base/json.h         # JSON API
│   ├── pith.h              # Main header
│   └── pith_*.h            # Module headers
├── src/
│   ├── base/json.c         # JSON implementation
│   ├── lib/                # Core library
│   ├── cli/                # CLI commands
│   └── main.c              # Program entry point
└── tests/                  # Unit tests
```

### Comment Style

Use Doxygen-style comments for all public APIs:

```c
/**
 * @brief Function description
 *
 * @param param1 Description of parameter 1
 * @param param2 Description of parameter 2
 * @return return_type Description of return value
 * @retval 0 Description of success
 * @retval -1 Description of error
 */
int my_function(int param1, const char *param2) {
    // Implementation
}
```

## Testing

### Running Tests

```bash
# Build tests
cmake -S . -B build -DPITH_BUILD_TESTS=ON
cmake --build build

# Run all tests
ctest --test-dir build

# Run specific test
ctest --test-dir build -R test_agent

# Run with verbose output
ctest --test-dir build -V
```

### Test Requirements

- All tests must pass
- New features should include tests
- Tests should be deterministic
- Use `pith_init()` and `pith_shutdown()` in tests

### Test Structure

```c
/**
 * @test Test function name
 */
static int test_function_name(void) {
    /* Setup */
    /* Execute */
    /* Verify */
    /* Cleanup */
    
    return 0;
}

/**
 * @brief Test runner
 */
static int run_tests(void) {
    int failures = 0;
    failures += test_function_name();
    return failures;
}
```

## Making Changes

### Bug Fixes

1. Create an issue describing the bug
2. Fork the repository
3. Create a branch: `git checkout -b fix/issue-123`
4. Make your changes
5. Add/update tests
6. Ensure all tests pass
7. Submit a pull request

### New Features

1. Create an issue describing the feature
2. Discuss implementation approach
3. Create a branch: `git checkout -b feature/new-feature`
4. Implement the feature
5. Add tests
6. Update documentation
7. Ensure all tests pass
8. Submit a pull request

### Performance Improvements

1. Profile first to identify bottlenecks
2. Make targeted changes
3. Add benchmarks if applicable
4. Document performance characteristics

## Code Review

### Review Checklist

- [ ] All tests pass
- [ ] Code follows style guidelines
- [ ] Comments are clear and accurate
- [ ] No unnecessary dependencies
- [ ] Error handling is complete
- [ ] Memory management is correct
- [ ] Platform compatibility maintained
- [ ] Documentation is updated

### Review Process

1. Submit pull request
2. Automatic CI runs (build, test)
3. Maintainer review
4. Discussion and feedback
5. Final merge

## Documentation

### Updating API Documentation

```markdown
# Function Name

@brief Short description

@param parameter Description
@return Return value description
```

### Updating Examples

Add examples in the README.md for major features:

```bash
# Example command
pith --option "prompt"
```

### Adding New Commands

1. Update CLI reference
2. Add example usage
3. Document error conditions

## Platform Compatibility

### Cross-Platform Considerations

- Use `pith_platform_*` functions for platform-specific operations
- Test on at least one platform per category:
  - Linux (GCC/Clang)
  - macOS (Clang)
  - Windows (MSVC)

### Platform Detection

```c
#ifdef _WIN32
    /* Windows-specific code */
#else
    /* POSIX-specific code */
#endif
```

## License

By contributing, you agree that your contributions will be licensed under the MIT License.

## Code of Conduct

- Be respectful and constructive
- Focus on technical discussions
- Help others learn
- Accept constructive criticism

## Questions?

- Open an issue for bugs or feature requests
- Join the discussion on GitHub

## Acknowledgments

This project is a C port of [pith](https://github.com/freezestudio/pith). All contributions should maintain compatibility with the original implementation's goals and design.
