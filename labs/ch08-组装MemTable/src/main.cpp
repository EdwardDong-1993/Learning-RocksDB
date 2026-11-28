// 第 8 章演示：组装成引擎 —— 写入 / 覆盖 / 墓碑 / 重启恢复 / 增量追加
// 三幕剧情模拟"开机 → 崩溃重启 → 再重启"（同一进程内重开, 每幕析构上一个句柄）

#include <cstdio>
#include <memory>
#include <string>

#include "db.h"

static const char* kDbFile = "mr_db.wal";

static void show_get(MiniDB& db, const char* key) {
    std::string v;
    switch (db.get(key, &v)) {
        case MemTable::kFound:
            std::printf("  get(%s) = \"%s\"\n", key, v.c_str());
            break;
        case MemTable::kDeleted:
            std::printf("  get(%s) = <已删除: 墓碑生效>\n", key);
            break;
        default:
            std::printf("  get(%s) = <未找到>\n", key);
            break;
    }
}

int main() {
    ::unlink(kDbFile);   // 保证演示可重复（从全新库开始）

    // ── 幕一：全新库，写入 4 条 + 覆盖 + 删除 ──
    {
        std::unique_ptr<MiniDB> db;
        if (!MiniDB::open(kDbFile, &db)) return 1;
        db->put("user:1", "v1");
        db->put("user:2", "v2");
        db->put("user:1", "v1.1");    // 覆盖（新版本, seq 更大）
        db->del("user:2");            // 墓碑
        std::printf("=== 幕一: 写入(含覆盖/删除) 后查询 ===\n");
        show_get(*db, "user:1");
        show_get(*db, "user:2");
        show_get(*db, "user:3");
    }   // db 析构: WAL close —— 模拟优雅关机

    // ── 幕二：重启，WAL 恢复，验证数据全活 ──
    {
        std::unique_ptr<MiniDB> db;
        if (!MiniDB::open(kDbFile, &db)) return 1;
        std::printf("\n=== 幕二: 重启后恢复 ===\n");
        show_get(*db, "user:1");
        show_get(*db, "user:2");
        std::printf("  (last_seq 恢复为 %llu, entry 数 %zu)\n",
                    (unsigned long long)db->last_seq(), db->entry_count());
        db->put("user:3", "v3");      // 恢复后继续写（Append 模式验证）
    }

    // ── 幕三：再重启，增量追加的数据也要在 ──
    {
        std::unique_ptr<MiniDB> db;
        if (!MiniDB::open(kDbFile, &db)) return 1;
        std::printf("\n=== 幕三: 二次重启(验证增量追加) ===\n");
        show_get(*db, "user:1");
        show_get(*db, "user:3");
        std::printf("  (last_seq=%llu, entry 数 %zu, 内存 %.1f KB)\n",
                    (unsigned long long)db->last_seq(), db->entry_count(),
                    db->mem_usage() / 1024.0);
        std::printf("\n结论: 写入 → 崩溃重启 → 恢复 → 继续写 的完整闭环成立\n");
    }

    ::unlink(kDbFile);
    return 0;
}
