#include "ui/Strings.h"

#include <catch_amalgamated.hpp>

using bitlody::ui::Strings;

TEST_CASE("localized desktop resources have deterministic fallbacks") {
    const Strings table("entry\tOne\t保存工程文件\nonly\tEnglish\nregional\tSave\t保存\t另存\r\n");
    CHECK(table.get("entry", "zh-Hant") == "儲存專案檔案");
    CHECK(table.get("regional", "zh-Hant") == "另存");
    CHECK(table.get("only", "zh") == "English");
    CHECK(table.get("entry", "unavailable") == "One");
    CHECK(table.get("unknown", "zh") == "unknown");
    const auto& desktop = Strings::desktop();
    CHECK(desktop.get("file.recovery", "zh-Hant") == "專案復原");
    CHECK(desktop.get("track.freeze", "zh") == "冻结轨道");
    CHECK(desktop.get("roll.exit", "en") == "Exit multi-clip view");
}
