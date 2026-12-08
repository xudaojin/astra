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
// 系统状态发布端示例：一个继承 astra::Node 的节点，每秒把一整帧 aos.status.msg
// 的 StatusSnapshot 发到单一 topic /aos/status。
//
// 用法：  ./astra_example_status_publisher [--domain-id N] [--count M]
//   --count M  发满 M 帧后退出（默认一直发到 Ctrl+C）。
//
// 为什么是一帧：状态各组分的采集是同一时刻做的，合成一条消息后订阅端拿到的
// 就是自洽的快照（不会出现"内存是上一秒、磁盘是这一秒"）；同时只占用一个 topic，
// 发现与 QoS 配置都更简单。
//
// 类型来自 examples/idl/status.idl：IDL 生成的类型是公开成员结构体（docs/08 §3），
// 所以这里没有 set_xxx()/mutable_xxx()/add_xxx()，只有成员赋值与 sequence 的 push_back。

#include <astra/rclcpp/rclcpp.hpp>

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <string>

// 生成头一个类型一个文件，命名空间路径 + snake_case 文件名；这一个头已经 include 了
// StatusSnapshot 引用的六个类型（生成器按依赖写 #include）。
#include "aos/status/msg/status_snapshot.hpp"

namespace
{
    /// 0 表示不限制（一直发到 Ctrl+C）。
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

    int64_t NowNanoseconds()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }
} // namespace

class StatusPublisher : public astra::Node
{
public:
    explicit StatusPublisher(std::size_t limit = 0) : Node("status_publisher"), limit_(limit), frame_(0)
    {
        publisher_ = this->create_publisher<aos::status::msg::StatusSnapshot>("/aos/status", 10);
        timer_ = this->create_wall_timer(std::chrono::seconds(1), std::bind(&StatusPublisher::PublishFrame, this));

        ALOGI << "Status publisher started: /aos/status at 1 Hz";
    }

private:
    void PublishFrame()
    {
        aos::status::msg::StatusSnapshot snapshot;
        FillDevice(snapshot.device);
        FillMemory(snapshot.memory);
        FillGpu(snapshot.gpu);
        FillDisks(snapshot.disks);
        FillNetworks(snapshot.networks);
        FillLoad(snapshot.load);
        snapshot.stamp_ns = NowNanoseconds();

        publisher_->publish(snapshot);

        ++frame_;
        ALOGI << "frame #" << frame_ << " published on /aos/status";

        if (limit_ > 0 && frame_ >= limit_)
        {
            timer_->cancel();
            astra::shutdown();
        }
    }

    void FillDevice(aos::status::msg::DeviceInfo& device)
    {
        device.model = "orin-agx";
        device.cores = 8;
        device.usage_percent = 32.5F + static_cast<float>(frame_ % 10);
        // 旧消息集里每个元素一个 add_core_usage_percent()；IDL 的 sequence<float> 就是 std::vector<float>。
        for (int core = 0; core < 8; ++core)
        {
            device.core_usage_percent.push_back(20.0F + static_cast<float>((frame_ + core) % 40));
        }
        device.temperature_c = 54.5F;
        device.power_mode = "MAXN";
        device.cpu_model = "Cortex-A78AE";
        device.machine_id = "HT-TEST-0001";
    }

    void FillMemory(aos::status::msg::MemoryInfo& memory)
    {
        const double total = 16.0 * 1024.0 * 1024.0 * 1024.0;
        memory.total = total;
        memory.free = total * 0.4;
        memory.used = total * 0.6;
    }

    void FillGpu(aos::status::msg::GpuInfo& gpu)
    {
        gpu.available = true;
        gpu.model = "GA10B";
        gpu.usage_percent = 45.0F;
        gpu.frequency_mhz = 918;
        gpu.max_frequency_mhz = 1300;
        gpu.temperature_c = 48.0F;
    }

    void FillDisks(aos::status::msg::DiskInfoList& disks)
    {
        // 旧消息集的 repeated DiskInfo + add_disks() 在这里就是
        // std::vector<DiskInfo> + push_back()：先追加一个默认构造的元素，再填它的成员。
        disks.disks.push_back(aos::status::msg::DiskInfo{});
        aos::status::msg::DiskInfo& root = disks.disks.back();
        root.device = "/dev/nvme0n1";
        root.partlabel = "APP";
        root.mount_point = "/";
        root.mounted = true;
        root.total = 512.0 * 1024.0 * 1024.0 * 1024.0;
        root.free = 200.0 * 1024.0 * 1024.0 * 1024.0;
        root.used = 312.0 * 1024.0 * 1024.0 * 1024.0;
        root.read_bytes = 1.2e12;
        root.write_bytes = 3.4e11;
        root.read_rate = 4.0e6;
        root.write_rate = 1.5e6;

        disks.disks.push_back(aos::status::msg::DiskInfo{});
        aos::status::msg::DiskInfo& data = disks.disks.back();
        data.device = "/dev/nvme1n1";
        data.partlabel = "DATA";
        data.mount_point = "/data";
        data.mounted = true;
        data.total = 1024.0 * 1024.0 * 1024.0 * 1024.0;
        data.free = 800.0 * 1024.0 * 1024.0 * 1024.0;
        data.used = 224.0 * 1024.0 * 1024.0 * 1024.0;
        data.read_bytes = 2.0e11;
        data.write_bytes = 9.0e11;
        data.read_rate = 1.0e6;
        data.write_rate = 2.5e6;
    }

    void FillNetworks(aos::status::msg::NetworkInfoList& networks)
    {
        networks.networks.push_back(aos::status::msg::NetworkInfo{});
        aos::status::msg::NetworkInfo& uplink = networks.networks.back();
        uplink.name = "eth0";
        uplink.up = true;
        uplink.speed_mbps = 1000.0;
        uplink.rx_bytes = 5.6e9;
        uplink.tx_bytes = 2.3e9;
        uplink.rx_rate = 125000.0;
        uplink.tx_rate = 64000.0;
        // sequence<string> 就是 std::vector<std::string>。
        uplink.ip_addresses.push_back("192.168.9.40");
        uplink.ip_addresses.push_back("fe80::1c2d:3e4f:5a6b:7c8d");

        networks.networks.push_back(aos::status::msg::NetworkInfo{});
        aos::status::msg::NetworkInfo& sensor = networks.networks.back();
        sensor.name = "enp1s0";
        sensor.up = true;
        sensor.speed_mbps = 2500.0;
        sensor.rx_bytes = 1.1e10;
        sensor.tx_bytes = 4.0e8;
        sensor.rx_rate = 3.0e6;
        sensor.tx_rate = 5.0e4;
        sensor.ip_addresses.push_back("10.0.0.2");
    }

    void FillLoad(aos::status::msg::LoadInfo& load)
    {
        load.load1 = 1.25;
        load.load5 = 0.98;
        load.load15 = 0.75;
    }

    astra::Publisher<aos::status::msg::StatusSnapshot>::SharedPtr publisher_;
    astra::Timer::SharedPtr timer_;
    std::size_t limit_;
    std::size_t frame_;
};

int main(int argc, char** argv)
{
    const std::size_t limit = FrameLimit(argc, argv);
    astra::init(argc, argv);
    astra::spin(std::make_shared<StatusPublisher>(limit));
    astra::shutdown();
    return 0;
}
