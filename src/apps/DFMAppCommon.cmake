# SPDX-FileCopyrightText: 2026 UnionTech Software Technology Co., Ltd.
#
# SPDX-License-Identifier: GPL-3.0-or-later

# Apps 层公共配置：参照 services 层 commit 7af56fd 的 target 化函数模式。
# 将 safemode 的源文件/头文件/独有依赖直接注入调用方 target，不创建独立库。
#
# 用法（在 add_executable 之后调用）：
#   include(${CMAKE_SOURCE_DIR}/src/apps/DFMAppCommon.cmake)
#   dfm_apply_app_safemode_to_target(${PROJECT_NAME})
function(dfm_apply_app_safemode_to_target target_name)
    message(STATUS "DFM: Applying safemode to target: ${target_name}")

    find_package(Qt5 COMPONENTS DBus REQUIRED)

    target_sources(${target_name} PRIVATE
        ${CMAKE_SOURCE_DIR}/src/apps/common/safemode/safemode.cpp
        ${CMAKE_SOURCE_DIR}/src/apps/common/safemode/pluginblacklist.cpp
    )
    target_include_directories(${target_name} PRIVATE
        ${CMAKE_SOURCE_DIR}/src/apps/common/safemode
    )
    # pluginblacklist.cpp 的 resolvePluginPath() 通过 #ifdef EXTENSIONS_PATH 搜索第三方扩展
    # 目录以做哈希比对自动恢复；但 app 层的 config.h 不含该宏（仅 dfmplugin-utils 定义），
    # 导致扩展插件更新后无法被定位、自动恢复失效。此处显式注入，与 dfmplugin-utils 取值一致。
    target_compile_definitions(${target_name} PRIVATE
        EXTENSIONS_PATH="${DFM_PLUGIN_DIR}/extensions"
    )
    # DBus: pluginblacklist.cpp 的 showNotification 用 QDBusMessage。
    # dl: pluginblacklist.cpp 的 dladdr/backtrace 归因。
    target_link_libraries(${target_name} PRIVATE
        Qt5::DBus
        ${CMAKE_DL_LIBS}
    )

    message(STATUS "DFM: Safemode applied successfully")
endfunction()
