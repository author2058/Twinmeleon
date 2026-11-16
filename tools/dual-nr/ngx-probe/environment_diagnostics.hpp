#pragma once
#include "environment.hpp"

namespace ngx_environment {
inline bool CanChooseEnvironment(const Environment& entry) {return !entry.uninitialized&&entry.UnavailableReason(true).empty();}
inline std::string AvailabilityHint(const Environment& entry,bool chinese,bool choosing_entry=false) {
    if(entry.uninitialized)return chinese?
        "未初始化：尚未安装插件。\n1. 打开此环境的文件夹，或复制路径。\n2. 在安装工具中选择该文件夹内的 Twinmeleon.NgxHost.exe，并完成插件安装。也可将完整插件包解压到此文件夹。\n3. 回到游戏后会自动扫描一次；如果已经扫过，请点击插件工作目录旁的刷新按钮。\n4. 扫描成功后，在 A 路或 B 路选择此环境并应用更改。":
        "Not initialized: no plugin is installed.\n1. Open this environment's folder or copy its path.\n2. Select Twinmeleon.NgxHost.exe in that folder with your installer, or extract a complete plugin package there.\n3. Returning to the game scans once. If that scan already ran, use Refresh beside the plugin workspace.\n4. Select this environment for lane A or B and apply changes.";
    const auto reason=entry.UnavailableReason(choosing_entry);if(!chinese||reason.empty())return reason;
    for(const auto& [english,translated]:std::initializer_list<std::pair<std::string_view,std::string_view>>{
        {"No supported native Windows proxy or ReShade add-on startup entry: ","未找到支持的 Windows 代理或 ReShade 插件入口："},
        {"Could not automatically determine the plugin startup chain: multiple native startup entries","无法自动确定此插件的启动方式：检测到多个原生入口"},
        {"Could not automatically determine the plugin startup chain: no native startup entry","无法自动确定此插件的启动方式：未找到原生入口"},
        {"Selected native startup entry is not a package DLL: ","所选启动入口不是此插件包中的可用 DLL："},
        {"Native entry alias source is missing: ","原生入口引用的源文件不存在："},
        {"Native entry alias source no longer exposes its Windows startup contract: ","原生入口源文件已不再提供所需的 Windows 启动接口："},
        {"Package directory is missing: ","插件包目录不存在："},
        {"Owned runtime directory is missing: ","Twinmeleon 运行库目录不存在："},
        {"No entry implements ","未找到实现以下接口的模块："},
        {"Multiple entries implement ","发现多个实现以下接口的模块："},
        {"Helper or device provider is missing","宿主程序或图形运行库不存在"},
        {"Selected native startup entry is missing","所选原生启动入口不存在"},
        {"Package or working directory is missing","插件包目录或工作目录不存在"},
        {"Selected NGX runtime is missing","所选 NGX 运行库不存在"},
        {"Unsupported graphics or input interface","不支持此图形或输入接口"},
        {"Unsupported host processing interface","不支持此宿主处理接口"},
        {"Environment description cannot be read","无法读取环境配置文件"},
        {"Unexpected environment description section","环境配置文件的节名不正确"},
        {"Invalid or duplicate environment field","环境配置包含无效或重复字段"},
        {"Unsupported environment description format","不支持此环境配置格式"},
        {"Missing environment field: ","环境配置缺少字段："},
        {"Environment ID differs from its directory","环境 ID 与目录名称不一致"},
        {"Invalid environment ID","环境 ID 无效"},
        {"Environment descriptions require UTF-8 without BOM","环境配置必须使用无 BOM 的 UTF-8 编码"}})
        if(reason.starts_with(english))return std::string(translated)+reason.substr(english.size());
    return "此环境不可用。\n诊断详情："+reason;
}
}
