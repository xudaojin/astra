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
// 系统状态订阅端示例：订阅单一 topic /aos/status，每收到一帧 StatusSnapshot 打印摘要。
//
// 用法：  ./astra_example_status_subscriber [--domain-id N] [--count M]
//   --count M  收到 M 帧后退出（默认一直收到 Ctrl+C）。
//
// 类型来自 examples/idl/status.idl：生成的是公开成员结构体（docs/08 §3），
// 读字段就是读成员（device.model），没有 xxx() 访问器。

#include <astra/rclcpp/rclcpp.hpp>

#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <iomanip>
#include <memory>
#include <string>

#include "aos/status/msg/status_snapshot.hpp"

namespace
{
    std::size_t FrameLimit(int argc, char** argv)
    {
        for (int index = 1; index + 1 < argc; ++index)
        {
            if (std::strcmp(argv[index], "--count") == 0)
            {
                const long long value = std::strtoll(argv[index + 1], nullptr, 10);
                return (value > 0) ? static_cast<std::size_t>(value) : 0;
            }
        }
        return 0;
    }

    std::string JoinAddresses(const aos::status::msg::NetworkInfo& network)
    {
        std::string addresses;
        // repeated string -> std::vector<std::string>。
        for (const std::string& address : network.ip_addresses)
        {
            addresses += (addresses.empty() ? "" : ",") + address;
        }
        return addresses;
    }
} // namespace

class StatusSubscriber : public astra::Node
{
public:
    explicit StatusSubscriber(std::size_t limit = 0) : Node("status_subscriber"), limit_(limit), frames_(0)
    {
        subscription_ = this->create_subscription<aos::status::msg::StatusSnapshot>(
            "/aos/status", 10, std::bind(&StatusSubscriber::OnSnapshot, this, std::placeholders::_1));

        ALOGI << "Subscriber node started: listening on /aos/status";
    }

private:
    void OnSnapshot(std::shared_ptr<const aos::status::msg::StatusSnapshot> snapshot)
    {
        ++frames_;

        // 一帧内的六组状态是同一时刻采集的，打印时按组分行，便于对照。
        const aos::status::msg::DeviceInfo& device = snapshot->device;
        ALOGI
            << "frame #" << frames_ << " stamp_ns=" << static_cast<long long>(snapshot->stamp_ns)
            << " DeviceInfo: model=" << device.model << " cpu=" << device.cpu_model << " machine=" << device.machine_id
            << " cores=" << static_cast<int>(device.cores) << std::fixed << std::setprecision(1)
            << " usage=" << device.usage_percent << "% temp=" << device.temperature_c
            << "C cores_reported=" << device.core_usage_percent.size();

        const aos::status::msg::MemoryInfo& memory = snapshot->memory;
        ALOGI << std::fixed << std::setprecision(1) << "  MemoryInfo: used=" << memory.used / 1073741824.0
                 << " GiB of " << memory.total / 1073741824.0 << " GiB";

        const aos::status::msg::GpuInfo& gpu = snapshot->gpu;
        if (gpu.available)
        {
            ALOGI << "  GpuInfo: " << gpu.model << std::fixed << std::setprecision(1)
                     << " usage=" << gpu.usage_percent << "%" << " freq=" << static_cast<int>(gpu.frequency_mhz) << "/"
                     << static_cast<int>(gpu.max_frequency_mhz) << " MHz temp=" << gpu.temperature_c << "C";
        }
        else
        {
            ALOGI << "  GpuInfo: not available on this platform";
        }

        // 嵌套的 list 消息里就是 std::vector<DiskInfo>。
        for (const aos::status::msg::DiskInfo& disk : snapshot->disks.disks)
        {
            ALOGI
                << "  DiskInfo: " << disk.device << " (" << disk.partlabel << ") on " << disk.mount_point
                << " mounted=" << (disk.mounted ? 1 : 0) << std::fixed << std::setprecision(1)
                << " used=" << disk.used / 1073741824.0 << "/" << disk.total / 1073741824.0 << " GiB"
                << " rw=" << disk.read_rate / 1048576.0 << "/" << disk.write_rate / 1048576.0 << " MB/s";
        }

        for (const aos::status::msg::NetworkInfo& network : snapshot->networks.networks)
        {
            ALOGI
                << "  NetworkInfo: " << network.name << " up=" << (network.up ? 1 : 0) << std::fixed
                << std::setprecision(0) << " speed=" << network.speed_mbps << " Mbit/s" << std::setprecision(1)
                << " rx=" << network.rx_rate / 1024.0 << " kB/s tx=" << network.tx_rate / 1024.0 << " kB/s"
                << " ip=" << JoinAddresses(network);
        }

        const aos::status::msg::LoadInfo& load = snapshot->load;
        ALOGI << std::fixed << std::setprecision(2) << "  LoadInfo: " << load.load1 << " " << load.load5 << " "
                 << load.load15;

        if (limit_ > 0 && frames_ >= limit_)
        {
            astra::shutdown();
        }
    }

    astra::Subscription<aos::status::msg::StatusSnapshot>::SharedPtr subscription_;
    std::size_t limit_;
    std::size_t frames_;
};

int main(int argc, char** argv)
{
    const std::size_t limit = FrameLimit(argc, argv);
    astra::init(argc, argv);
    astra::spin(std::make_shared<StatusSubscriber>(limit));
    astra::shutdown();
    return 0;
}
