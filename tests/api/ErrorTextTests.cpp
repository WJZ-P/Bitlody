// What a person reads when something went wrong.
#include "api/ErrorText.h"

#include <catch_amalgamated.hpp>

using namespace bitlody;

TEST_CASE("errors are told in the language of the interface") {
    const Error lost = makeError("not_found", "There is no clip c9.");
    CHECK(errorText(lost, false) == "There is no clip c9.");
    CHECK(errorText(lost, true) == "找不到要操作的内容，它可能已经被删除（There is no clip c9.）");
    CHECK(errorText(makeError("write_failed", "Could not write /x."), true) == "写入失败，请检查文件夹权限和磁盘空间");
    CHECK(errorText(makeError("something_new", "Odd."), true) == "操作没有完成（Odd.）");
    CHECK(errorText(makeError("something_new", ""), true) == "操作没有完成");
}
