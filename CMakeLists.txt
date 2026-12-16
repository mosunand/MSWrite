cmake_minimum_required(VERSION 3.21)

# ---- 版本号唯一来源:src/version.h ----------------------------------------
# 发版只改 src/version.h 里的三个数字;这里解析后用于:
#   · project() 版本 / 测试目标的编译宏
#   · 生成 resources/app.rc(Windows 文件属性)
#   · scripts/make-installer.ps1 也解析同一文件(安装包版本)
# 解析失败直接 FATAL_ERROR,避免悄悄产出一个版本号错误的发布物。
# 显式声明 configure 依赖:改版本号后自动重跑 CMake,重新生成 app.rc
# (否则只重编 main.cpp,exe 内部版本变了、文件属性还是旧的)。
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h")
foreach(_part MAJOR MINOR PATCH)
    file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h" _line
         REGEX "^#define MSWRITE_VERSION_${_part} +[0-9]+")
    if (NOT _line)
        message(FATAL_ERROR "src/version.h 缺少 MSWRITE_VERSION_${_part}")
    endif()
    string(REGEX MATCH "[0-9]+$" _num "${_line}")
    set(MSWRITE_VERSION_${_part} "${_num}")
endforeach()
set(MSWRITE_VERSION
    "${MSWRITE_VERSION_MAJOR}.${MSWRITE_VERSION_MINOR}.${MSWRITE_VERSION_PATCH}")
# 预发布后缀(version.h 中带引号的字符串,可空):"" = 正式版;"beta" → 3.5.0-beta。
# 只进【显示串】;文件属性数字段与安装包 VersionInfoVersion 保持纯数字。
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/src/version.h" _full_header)
string(REGEX MATCH "MSWRITE_VERSION_SUFFIX +\"([^\"]*)\"" _suffixLine
             "${_full_header}")
set(MSWRITE_VERSION_SUFFIX "${CMAKE_MATCH_1}")
if (MSWRITE_VERSION_SUFFIX STREQUAL "")
    set(MSWRITE_VERSION_DISPLAY "${MSWRITE_VERSION}")
else()
    set(MSWRITE_VERSION_DISPLAY "${MSWRITE_VERSION}-${MSWRITE_VERSION_SUFFIX}")
endif()
# VERSIONINFO 的 FILEVERSION/PRODUCTVERSION 必须是四段逗号分隔数字;
# FileVersion 字符串按 Windows 惯例写四段点分(3.5.0.0),ProductVersion 用显示串
set(MSWRITE_VERSION_COMMA
    "${MSWRITE_VERSION_MAJOR},${MSWRITE_VERSION_MINOR},${MSWRITE_VERSION_PATCH},0")
set(MSWRITE_VERSION_DOTTED
    "${MSWRITE_VERSION_MAJOR}.${MSWRITE_VERSION_MINOR}.${MSWRITE_VERSION_PATCH}.0")

project(Mswrite VERSION ${MSWRITE_VERSION} LANGUAGES CXX)

# Windows 版本资源:模板里的占位符全部来自上面的解析结果,
# 图标用绝对路径,生成文件放构建目录,源码树保持干净。
set(MSWRITE_ICON_PATH "${CMAKE_CURRENT_SOURCE_DIR}/logo.ico")
configure_file(resources/app.rc.in "${CMAKE_CURRENT_BINARY_DIR}/app.rc" @ONLY)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

option(MSWRITE_BUILD_TESTS "Build native regression checks" ON)
option(MSWRITE_BUILD_PRINT_DEMO "Build the standalone PDF print demo" OFF)

# Diagram configuration is untrusted document data, not JavaScript to execute.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS scripts/harden-vditor.ps1)
execute_process(COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/scripts/harden-vditor.ps1"
                COMMAND_ERROR_IS_FATAL ANY)

find_package(Qt6 REQUIRED COMPONENTS Widgets Concurrent Network Sql Pdf PdfWidgets QuickWidgets QuickControls2)

add_executable(Mswrite WIN32
    src/main.cpp
    src/webviewhost.h      src/webviewhost.cpp
    src/bridge.h           src/bridge.cpp
    src/securitypolicy.h
    src/fileservice.h      src/fileservice.cpp
    src/outlinedock.h      src/outlinedock.cpp
    src/searchdock.h       src/searchdock.cpp
    src/quickopendialog.h  src/quickopendialog.cpp
    src/mainwindow.h       src/mainwindow.cpp
    src/documenttabbar.h   src/documenttabbar.cpp
    src/pdfview.h          src/pdfview.cpp
    src/pdfprintws2/PdfPrintWorkspaceWindow.h  src/pdfprintws2/PdfPrintWorkspaceWindow.cpp
    src/pdfprintws2/PdfThumbnailPanel.h        src/pdfprintws2/PdfThumbnailPanel.cpp
    src/pdfprintws2/PdfPreviewWidget.h         src/pdfprintws2/PdfPreviewWidget.cpp
    src/pdfprintws2/PrintSettingsPanel.h       src/pdfprintws2/PrintSettingsPanel.cpp
    src/pdfprintws2/PrintOptionBox.h           src/pdfprintws2/PrintOptionBox.cpp
    src/pdfprintws2/PrinterSelector.h          src/pdfprintws2/PrinterSelector.cpp
    src/pdfprintws2/PrintTaskPanel.h           src/pdfprintws2/PrintTaskPanel.cpp
    src/pdfprintws2/PrintPresetWidget.h        src/pdfprintws2/PrintPresetWidget.cpp
    src/pdfprintws2/PrintWorkspace.h           src/pdfprintws2/PrintWorkspace.cpp
    src/pdfprintws2/PrinterCapabilities.h
    src/pdfprintws2/PrintLayoutEngine.h        src/pdfprintws2/PrintLayoutEngine.cpp
    src/pdfprintws2/PrintController.h          src/pdfprintws2/PrintController.cpp
    src/pdfprintws2/PrinterManager.h           src/pdfprintws2/PrinterManager.cpp
    src/pdfprintws2/PrintJobManager.h          src/pdfprintws2/PrintJobManager.cpp
    src/pdfprintws2/PrintSettings.h
    src/pdfprintws2/PdfDocumentManager.h       src/pdfprintws2/PdfDocumentManager.cpp
    src/pdfprintws2/PdfRenderService.h         src/pdfprintws2/PdfRenderService.cpp
    src/pdfprintws2/PdfThumbnailCache.h
    src/pdfprintws2/ThemeManager.h             src/pdfprintws2/ThemeManager.cpp
    src/uidialogs.h        src/uidialogs.cpp
    src/welcomeoverlay.h   src/welcomeoverlay.cpp
    src/usagestats.h       src/usagestats.cpp
    src/statswindow.h      src/statswindow.cpp
    src/ai/Types.h
    src/ai/Http.h          src/ai/Http.cpp
    src/ai/LlmCodec.h      src/ai/LlmCodec.cpp
    src/ai/Llm.h           src/ai/Llm.cpp
    src/ai/AiProviders.h   src/ai/AiProviders.cpp
    src/ai/AiDoctor.h      src/ai/AiDoctor.cpp
    src/ai/MswriteSkill.h  src/ai/MswriteSkill.cpp
    src/ai/AiWorker.h      src/ai/AiWorker.cpp
    src/ai/AiChatDock.h    src/ai/AiChatDock.cpp
    src/ai/AiModelPicker.h
    src/ai/ChatView.h      src/ai/ChatView.cpp
    src/ai/ChatWebView.h   src/ai/ChatWebView.cpp
    src/ai/AiText.h        src/ai/AiText.cpp
    src/ai/AiCcSwitch.h    src/ai/AiCcSwitch.cpp
    src/ai/AiConfigDialog.h src/ai/AiConfigDialog.cpp
    resources/app.qrc
    "${CMAKE_CURRENT_BINARY_DIR}/app.rc"
)

target_include_directories(Mswrite PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2
)

# 源码目录注入:开发态运行时从源码树读取 resources/web 页面资源
# (版本号不再走编译宏:唯一来源 src/version.h,由 main.cpp 直接 include)
target_compile_definitions(Mswrite PRIVATE
    MSWRITE_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(Mswrite PRIVATE
    Qt6::Widgets
    Qt6::Concurrent
    Qt6::Network
    Qt6::Sql
    Qt6::Pdf
    Qt6::PdfWidgets
    Qt6::QuickWidgets
    Qt6::QuickControls2
    ole32
    gdi32
    winspool
    shlwapi
    dwmapi
)

# WebView2Loader.dll 放到 exe 旁边,运行时 LoadLibrary 动态加载
# Qt6 Pdf 两枚 DLL 一并复制:脱离 Qt 环境也能打开 PDF
add_custom_command(TARGET Mswrite POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2/WebView2Loader.dll
            $<TARGET_FILE_DIR:Mswrite>
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:Qt6::Pdf> $<TARGET_FILE_DIR:Mswrite>
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:Qt6::PdfWidgets> $<TARGET_FILE_DIR:Mswrite>
)

# PDF 打印工作台独立运行入口(开发/演示;同一模块同时编入 Mswrite)
set(PWS_MODULE_SOURCES
    src/pdfprintws2/PdfPrintWorkspaceWindow.h   src/pdfprintws2/PdfPrintWorkspaceWindow.cpp
    src/pdfprintws2/PdfThumbnailPanel.h        src/pdfprintws2/PdfThumbnailPanel.cpp
    src/pdfprintws2/PdfPreviewWidget.h         src/pdfprintws2/PdfPreviewWidget.cpp
    src/pdfprintws2/PrintSettingsPanel.h       src/pdfprintws2/PrintSettingsPanel.cpp
    src/pdfprintws2/PrintOptionBox.h           src/pdfprintws2/PrintOptionBox.cpp
    src/pdfprintws2/PrinterSelector.h          src/pdfprintws2/PrinterSelector.cpp
    src/pdfprintws2/PrintTaskPanel.h           src/pdfprintws2/PrintTaskPanel.cpp
    src/pdfprintws2/PrintPresetWidget.h        src/pdfprintws2/PrintPresetWidget.cpp
    src/pdfprintws2/PrintWorkspace.h           src/pdfprintws2/PrintWorkspace.cpp
    src/pdfprintws2/PrintLayoutEngine.h        src/pdfprintws2/PrintLayoutEngine.cpp
    src/pdfprintws2/PrintController.h          src/pdfprintws2/PrintController.cpp
    src/pdfprintws2/PrinterManager.h           src/pdfprintws2/PrinterManager.cpp
    src/pdfprintws2/PrintJobManager.h          src/pdfprintws2/PrintJobManager.cpp
    src/pdfprintws2/PrintSettings.h
    src/pdfprintws2/PdfDocumentManager.h       src/pdfprintws2/PdfDocumentManager.cpp
    src/pdfprintws2/PdfRenderService.h         src/pdfprintws2/PdfRenderService.cpp
    src/pdfprintws2/PdfThumbnailCache.h
    src/pdfprintws2/ThemeManager.h             src/pdfprintws2/ThemeManager.cpp
    src/pdfprintws2/PrinterCapabilities.h)
if(MSWRITE_BUILD_PRINT_DEMO)
add_executable(PdfPrintWorkspaceApp WIN32
    src/pdfprintws2/main_ws.cpp ${PWS_MODULE_SOURCES} resources/app.qrc)
target_include_directories(PdfPrintWorkspaceApp PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(PdfPrintWorkspaceApp PRIVATE
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Pdf Qt6::Concurrent
    gdi32 winspool shlwapi dwmapi)

endif()

if(MSWRITE_BUILD_TESTS)
    enable_testing()

    add_executable(MswriteCoreTests EXCLUDE_FROM_ALL scripts/tests/test-core.cpp src/fileservice.cpp src/fileservice.h src/ai/Http.cpp src/ai/LlmCodec.cpp src/ai/Llm.cpp src/ai/AiText.cpp)
    target_include_directories(MswriteCoreTests PRIVATE src)
    target_link_libraries(MswriteCoreTests PRIVATE Qt6::Core Qt6::Network)
    add_test(NAME core-safety COMMAND MswriteCoreTests)
    # 书写量记账器(纯 C++/无 Qt):统计口径的回归防线,直接编译单头文件测试
    add_executable(MswriteWriteTrackerTests EXCLUDE_FROM_ALL scripts/tests/test-write-tracker.cpp src/writetracker.h)
    target_include_directories(MswriteWriteTrackerTests PRIVATE src)
    add_test(NAME write-tracker COMMAND MswriteWriteTrackerTests)
    # 流式工具参数解码器:键/冒号/引号跨帧曾把 `{` 当正文写进文档
    add_executable(MswriteToolStreamTests EXCLUDE_FROM_ALL scripts/tests/test-tool-stream.cpp src/ai/ToolTextStream.h)
    target_include_directories(MswriteToolStreamTests PRIVATE src)
    target_link_libraries(MswriteToolStreamTests PRIVATE Qt6::Core)
    add_test(NAME tool-stream COMMAND MswriteToolStreamTests)
endif()
