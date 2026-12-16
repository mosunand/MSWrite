#pragma once
// ============================================================================
// Mswrite 版本号的【唯一来源】。
//
// 发版时只改本文件,以下所有地方会自动跟随,不要再去别处改:
//   1. 程序内显示:菜单"关于"、欢迎页、AI 诊断报告
//      (main.cpp 用 MSWRITE_VERSION(+后缀) 设置 QApplication::applicationVersion)
//   2. Windows 文件属性:资源管理器 → 右键 Mswrite.exe → 详细信息
//      (CMake 解析本文件生成 app.rc,见 resources/app.rc.in)
//   3. 安装包版本:scripts/make-installer.ps1 解析本文件,传给 Inno Setup
//      (installer/Mswrite.iss 只接收 /DAppVersion,不再写死)
//
// 规则:
//   · MAJOR/MINOR/PATCH 三行必须是纯十进制整数,不加引号、v 前缀
//     (Windows VERSIONINFO 的数字段只接受整数)。
//   · MSWRITE_VERSION_SUFFIX 是预发布后缀:正式版写 ""(空串),
//     预发布写 "beta"/"rc.1" 等,显示为 3.5.0-beta / 3.5.0-rc.1;
//     文件属性与安装包的【数字版本】始终用三段数字,后缀只进显示串。
// ============================================================================
#define MSWRITE_VERSION_MAJOR 3
#define MSWRITE_VERSION_MINOR 5
#define MSWRITE_VERSION_PATCH 0
#define MSWRITE_VERSION_SUFFIX "beta"

// ---- 以下自动拼装,不要手改 ----
#define MSWRITE_STRINGIFY_(x) #x
#define MSWRITE_STRINGIFY(x) MSWRITE_STRINGIFY_(x)

// 数字版本,形如 "3.5.0":文件属性数字段、安装包 VersionInfoVersion 用
#define MSWRITE_VERSION MSWRITE_STRINGIFY(MSWRITE_VERSION_MAJOR) "." \
                        MSWRITE_STRINGIFY(MSWRITE_VERSION_MINOR) "." \
                        MSWRITE_STRINGIFY(MSWRITE_VERSION_PATCH)
