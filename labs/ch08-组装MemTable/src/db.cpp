#include "db.h"

bool MiniDB::open(const std::string& wal_path, std::unique_ptr<MiniDB>* out) {
    std::unique_ptr<MiniDB> db(new MiniDB());
    db->mem_ = std::unique_ptr<MemTable>(new MemTable());

    // 1. 恢复：重放 WAL，零解码直插 MemTable（add_entry 内部顺带恢复 last_seq）
    for (const std::string& entry : WalReader::replay(wal_path)) {
        db->mem_->add_entry(entry);
    }

    // 2. 以 Append 模式重开 WAL —— 恢复后的新写入接在旧日志后面
    db->wal_ = std::unique_ptr<WalWriter>(new WalWriter(wal_path, WalWriter::Mode::kAppend));
    if (!db->wal_->ok()) return false;

    *out = std::move(db);
    return true;
}

bool MiniDB::write(ValueType type, std::string_view key, std::string_view value) {
    if (!wal_->ok()) return false;

    // ① seq 自增 + entry 编码（WAL 与 MemTable 吃同一份字节）
    uint64_t seq = mem_->last_seq() + 1;
    std::string entry = MemTable::encode_entry(seq, type, key, value);

    // ② 先写日志（Write-Ahead 的字面顺序：日志先于内存）
    if (!wal_->append(entry)) return false;

    // ③ 再进内存表
    mem_->add_entry(entry);

    // 注：教学版不逐条 sync —— 优雅关闭（析构 close）下数据经页缓存可达磁盘，
    // 本演示的"重启"即可恢复；崩溃安全的 sync 策略与代价见 ch05 / ch26。
    return true;
}

bool MiniDB::put(std::string_view key, std::string_view value) {
    return write(kTypeValue, key, value);
}

bool MiniDB::del(std::string_view key) {
    return write(kTypeDeletion, key, std::string_view{});   // 墓碑：无 value
}

MiniDB::GetResult MiniDB::get(std::string_view key, std::string* value) {
    return mem_->get(key, value);
}
