# HugLink 项目记忆

- 技术栈：Qt 6.5.3 / C++20 / CMake + Ninja / MSVC（本机 VS18 Community，MSVC 19.51；Qt 位于 C:\Qt\6.5.3\msvc2019_64）。
- 构建：`tools\build-package.cmd`（clean-first 全量编译 + ctest + 打包到 dist）；仅重打包用 `tools\package.cmd`。
- 日志：Log4Qt 1.6.0 静态库（`third_party/log4qt`，源自 HJBQ），初始化在 `apps/desktop/logging.cpp`，通过 `hug::log("hug.xxx")` 取 logger；输出 `<exe>/logs/HugLink.log`（UTF-8，5MB × 5 滚动，`HUG_LOG_DIR` 可覆盖）。日志类别：hug.app / hug.session / hug.screen / hug.office / hug.agent / hug.prefs。不记录 API Key 与截图内容，单元测试不初始化日志。
- CMake 约束：`add_subdirectory(third_party/log4qt)` 需放在 `find_package(Qt6 ...)` 之前（Log4Qt 自行发现 Qt5/6，否则 QT_MIN_VERSION 为空）；`agent` 以 PUBLIC 链接 `log4qt`。
