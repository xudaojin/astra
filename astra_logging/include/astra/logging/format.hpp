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
    /// 默认行格式：[时间] [级别] [logger]: 消息
    ///
    /// 例如 "[2026-12-04 21:06:04.142088982] [INFO] [publisher_node]: Hello"。
    /// 文件/行号与 pid/tid 不再默认输出；需要它们的人用下面的占位符自己拼。
    inline constexpr const char* kDefaultFormatPattern = "[{time}] [{severity}] [{logger}]: {message}";

    /// 完整控制一层：给定记录与是否需要 ANSI 颜色，返回**不含换行**的一行。
    /// 会被每一个 sink 在每条记录上调用，必须线程安全（多个线程会并发调用）。
    using Formatter = std::function<std::string(const LogRecord& record, bool use_color)>;

    /// 支持的占位符：{time} {severity} {logger} {file} {line} {tid} {pid} {message}
    ///   {time}     本地时间 "YYYY-mm-dd HH:MM:SS.nnnnnnnnn"
    ///   {file}     源文件名（只取 basename）
    ///   {{ 与 }}   输出字面量 '{' 与 '}'
    ///
    /// 空串表示恢复默认格式。未知或未闭合的占位符抛 std::invalid_argument，
    /// 并在消息里点名是哪一个——日志格式写错属于配置错误，不能被静默忽略。
    void set_format_pattern(const std::string& pattern);

    /// 高级接口：直接给渲染函数。传空（Formatter{}）表示回到当前 pattern。
    void set_formatter(Formatter formatter);

    /// 当前生效的 pattern（未自定义时返回 kDefaultFormatPattern）。
    std::string format_pattern();

    /// 用当前生效的 formatter 渲染一行，**不含**结尾换行。
    std::string format_record(const LogRecord& record, bool use_color = false);

} // namespace astra::logging

#endif // ASTRA_LOGGING_FORMAT_HPP_
