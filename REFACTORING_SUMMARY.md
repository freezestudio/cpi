# 项目重构摘要

## 扭平组织结构

本次重构消除了嵌套的 `pith-c/` 源目录，将所有源码、头文件、测试、脚本和文档合并到项目根目录。

- `pith-c/include/pith/*.h` → `include/pith/`
- `pith-c/src/lib/` → `src/lib/`
- `pith-c/src/cli/` → `src/cli/`
- `pith-c/src/main.c` → `src/main.c`
- `pith-c/tests/` → `tests/`
- `pith-c/docs/`、`scripts/`、`cmake/` 和项目文档 → 根目录对应目录
- 两份 CMake 配置合并为根目录单一 `CMakeLists.txt`
- 删除 `pith-c/` 及其构建产物

JSON 组件仍位于 `include/pith/base/` 和 `src/base/`，与 Pith-C 核心模块共享同一公共 include 根目录。

## 构建与验证

```bash
cmake -S . -B build
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

- Release 构建（含严格警告）：**7/7 测试通过**
- DEBUG + AddressSanitizer + UndefinedBehaviorSanitizer：**7/7 测试通过**
- 仅 JSON 构建（`-DCPI_BUILD_PITH_C=OFF`）：**1/1 测试通过**
- CLI `--version` smoke test 通过
- CLI option/defaultTools end-to-end regression tests 通过
- Bash 使用 upstream 的 shell 解析顺序，并清理背景进程组
- Bash 输出显示保留尾部，限制为 2000 行/50 KiB，并保留超长末行的截断处理
- 清理旧构建目录中的嵌套 `pith-c/` 产物，并删除空源目录

JSON 解析、序列化及工具结果所有权修复已保留在当前源码中。配置保存逻辑也改为检查 `snprintf` 返回长度，消除符号转换警告并避免截断。
