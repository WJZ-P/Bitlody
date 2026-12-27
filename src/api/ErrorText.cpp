#include "api/ErrorText.h"

#include <string_view>

namespace bitlody {

namespace {

struct Line { std::string_view code; const char* zh; bool original; };       // original: the message tells more than the code
constexpr Line kLines[] = {
    {"not_found", "找不到要操作的内容，它可能已经被删除", true},
    {"not_possible", "现在不能这样操作", true},
    {"not_allowed", "这个操作不被允许", true},
    {"locked", "所选内容或其链接副本所在的轨道已锁定，请先解锁", true},
    {"nothing_to_do", "没有需要改动的地方", false},
    {"empty", "这里还没有内容", false},
    {"missing_target", "请先选中要操作的轨道、片段或音符", false},
    {"out_of_range", "数值超出了允许的范围", true},
    {"invalid_params", "输入的内容无法识别", true},
    {"wrong_type", "输入的内容类型不对", true},
    {"bad_unit", "单位无法识别", true},
    {"wrong_kind", "这种内容不能这样操作", true},
    {"not_supported", "暂不支持这个操作", true},
    {"ambiguous", "有多个同名的内容，无法确定是哪一个", true},
    {"exists", "已经有同名的文件或预设", false},
    {"bad_file", "这个文件已损坏，或格式不对", false},
    {"newer_file", "这个文件由更新版本的 Bitlody 保存，请先更新软件", false},
    {"unsupported_format", "不支持这种文件格式", false},
    {"read_failed", "无法读取这个文件", false},
    {"write_failed", "写入失败，请检查文件夹权限和磁盘空间", false},
    {"no_file", "歌曲还没有保存过，请先选择保存位置", false},
    {"unsaved_changes", "当前歌曲有未保存的修改", false},
    {"too_long", "内容太长了", true},
    {"too_large", "内容太大了", true},
    {"too_many", "数量太多了", true},
    {"out_of_memory", "内存不够", false},
    {"busy", "正在忙，请稍后再试", false},
    {"not_ready", "还没有准备好，请稍后再试", true},
    {"cancelled", "已取消", false},
    {"timeout", "等待超时", false},
    {"offline", "没有网络连接", false},
    {"silent", "这段里没有任何声音", false},
    {"bad_device", "声音设备无法使用", true},
    {"plugin_failed", "插件出了问题", true},
    {"proposal_closed", "这个提案已经结束", false},
    {"already_decided", "这个提案已经处理过了", false},
};

}  // namespace

std::string errorText(const Error& error, bool chinese) {
    if (!chinese) return error.message;
    const char* text = "操作没有完成";
    bool original = true;
    for (const Line& line : kLines)
        if (line.code == error.code) {
            text = line.zh;
            original = line.original;
            break;
        }
    return original && !error.message.empty() ? std::string(text) + "（" + error.message + "）" : std::string(text);
}

}  // namespace bitlody
