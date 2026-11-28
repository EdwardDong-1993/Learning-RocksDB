// wal.h —— 第 5 章实战：WAL（写前日志）雏形
//        —— 第 8 章升级：支持 Append 模式（恢复后接着写, 不截断旧日志）
//
// 物理格式（8 字节头 + 变长 payload）：
//   +-------------+------------+---------------------+
//   | length (4B) | crc32 (4B) | payload (length B)  |
//   +-------------+------------+---------------------+
//
// payload 在第 8 章起有了具体含义: MemTable 的 entry 编码字节
// （恢复时零解码直插 —— 见 memtable.h 的 add_entry）

#pragma once

#include <string>
#include <vector>

#include "fd_guard.h"

class WalWriter {
public:
    enum class Mode {
        kTruncate,   // 全新日志（第 5 章行为）
        kAppend,     // 恢复后继续写：保留旧内容, 追加
    };

    explicit WalWriter(const std::string& path, Mode mode = Mode::kTruncate);

    // 追加一条记录：先在内存拼好完整 record，再一次 write() 顺序写
    bool append(const std::string& payload);

    // 把已写记录钉到物理磁盘（fdatasync）
    bool sync();

    bool ok() const { return valid_; }

private:
    FdGuard fd_;
    bool valid_ = false;
};

class WalReader {
public:
    // 崩溃恢复：逐条读取并校验 CRC。
    // 策略：遇到"读不满 / CRC 不对 / 疯狂长度"就地停止——
    // 尾部残留的撕裂记录被丢弃，之前已校验通过的记录全部保留。
    static std::vector<std::string> replay(const std::string& path);
};
