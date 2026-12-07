/******************************************************************************
 * Copyright 2026 The Waytous Authors. All Rights Reserved.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 *
 * @author  xudaojin
 * @email   xudaojin@waytous.com
 * @date    2026-11-05
 *****************************************************************************/
#ifndef ASTRA_LOGGING_FORMAT_HPP_
#define ASTRA_LOGGING_FORMAT_HPP_

#include <functional>
#include <string>

#include "astra/logging/log_record.hpp"

namespace astra::logging
{
    /// 默认行格式：时间戳 [级别] [进程名] 消息
    ///
    /// 例如 "2026-12-07 12:34:56.789 [INFO] [astra_example_publisher] Publishing: ..."。
    /// 三个必有组件是 Timestamp / Level / Message；ProgressName 是默认打开的可选组件，
    /// 用 set_progress_name_enabled(false) 关掉；File Context 与 Function Name 也是可选
    /// 组件，默认关闭，用 set_file_context_enabled / set_function_name_enabled 打开。
    inline constexpr const char* kDefaultFormatPattern = "{time} [{level}] [{progress_name}] {message}";

    /// 完整控制一层：给定记录与是否需要 ANSI 颜色，返回**不含换行**的一行。
    /// 会被每一个 sink 在每条记录上调用，必须线程安全（多个线程会并发调用）。
    using Formatter = std::function<std::string(const LogRecord& record, bool use_color)>;

    /// 支持的占位符：{time} {level} {progress_name} {message} {file} {line} {function}
    ///   {time}           本地时间 "YYYY-MM-DD hh:mm:ss.sss"（毫秒）
    ///   {level}          级别名 TRACE/DEBUG/INFO/WARN/ERROR/FATAL
    ///   {progress_name}  进程名（同一进程的每一行都相同；见 set_progress_name_enabled）
    ///   {message}        消息正文
    ///   {file}           源文件名（只取 basename）
    ///   {line}           行号
    ///   {function}       函数名
    ///   {{ 与 }}         输出字面量 '{' 与 '}'
    ///
    /// logger 名不是组件，也不再有占位符：它是程序化的过滤/API 句柄（Logger::name()），
    /// 不进日志行；要区分进程用 {progress_name}。
    ///
    /// 时间戳不可关闭：pattern 必须包含 {time}，缺了它（或出现未知/未闭合的占位符）
    /// 就抛 std::invalid_argument 并在消息里点名原因与可用占位符——日志格式写错属于
    /// 配置错误，不能被静默忽略，也不会「悄悄少一个组件」。空串表示恢复默认格式。
    void set_format_pattern(const std::string& pattern);

    /// 高级接口：直接给渲染函数。传空（Formatter{}）表示回到当前 pattern。
    ///
    /// 自定义 Formatter 接管整行（可选择是否附上 File Context / Function Name），
    /// 但时间戳这条硬规则仍由 format_record 兜底：返回的行若不以此记录的时间戳开头，
    /// 就把 "<时间戳> " 补在最前面。
    void set_formatter(Formatter formatter);

    /// 当前生效的 pattern（未自定义时返回 kDefaultFormatPattern）。
    std::string format_pattern();

    /// 可选组件 ProgressName：行里的进程名。默认**打开**。
    ///
    /// 关掉后这一组件不出现在任何行里：pattern 里的 {progress_name} 连同它所在的
    /// "[...]" 一起消失（不会留下空的方括号或双空格）。自定义 formatter 接管整行，
    /// 因此不受此开关影响。
    ///
    /// 名字在进程启动时算一次并缓存（initialize() 或第一行日志，谁先到算谁），
    /// 优先取 argv[0] 的 basename，取不到用 /proc/self/exe 的 basename，再取不到用
    /// "astra"；同一进程的每一行都一致。
    void set_progress_name_enabled(bool enabled);
    bool progress_name_enabled();

    /// 可选组件 File Context：打开时在行尾追加 " [<file>:<line>]"。默认关闭。
    ///
    /// pattern 里已经写了 {file} 或 {line} 时不再追加，避免同一信息出现两次。
    void set_file_context_enabled(bool enabled);
    bool file_context_enabled();

    /// 可选组件 Function Name：打开时在行尾追加 " [<function>]"。默认关闭。
    ///
    /// pattern 里已经写了 {function} 时不再追加。
    void set_function_name_enabled(bool enabled);
    bool function_name_enabled();

    /// 用当前生效的 formatter 渲染一行，**不含**结尾换行。
    std::string format_record(const LogRecord& record, bool use_color = false);

} // namespace astra::logging

#endif // ASTRA_LOGGING_FORMAT_HPP_
