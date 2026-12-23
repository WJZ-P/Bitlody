"""Makes assets/lang/zh-Hant.txt, with which the interface shows its Chinese texts in Traditional characters.

    pip install opencc-python-reimplemented
    python3 tools/lang/make_traditional.py [--list]

The program only contains Simplified Chinese. When it draws, it replaces the longest entry of this table that
fits. The table holds the terms below, the phrases of OpenCC (Apache License 2.0) that occur in our texts, and
all single characters. Run it again after adding texts; --list prints every text in both forms for reading.
"""
import re
import sys
from pathlib import Path

import opencc

ROOT = Path(__file__).resolve().parents[2]
HAN = re.compile(r"[\u3400-\u9fff]")

# What music programs and systems in Taiwan call things. These win over everything else.
TERMS = {
    "简体中文": "简体中文",  # every language is listed under its own name
    "流媒体": "串流", "兼容": "相容", "滚动": "捲動", "当前": "目前",
    "配置": "設定", "音频": "音訊", "轨道": "音軌", "分轨": "分軌", "返回轨": "返回軌", "插件": "外掛", "采样": "取樣", "采样率": "取樣率", "均衡": "等化", "均衡器": "等化器",
    "混响": "殘響", "延迟": "延遲", "调制": "調變", "钢琴卷帘": "鋼琴捲軸", "工程": "專案", "设置": "設定", "保存": "儲存", "另存为": "另存為",
    "打开": "開啟", "关闭": "關閉", "文件": "檔案", "文件夹": "資料夾", "默认": "預設", "快捷键": "快速鍵", "撤销": "復原", "重做": "重做",
    "鼠标": "滑鼠", "菜单": "選單", "窗口": "視窗", "搜索": "搜尋", "声卡": "音效卡", "显卡": "顯示卡", "导出": "匯出", "导入": "匯入",
    "网格": "格線", "步进格": "步進格", "剪切": "剪下", "复制": "複製", "粘贴": "貼上", "编组": "群組", "发送": "傳送", "密钥": "金鑰", "令牌": "權杖",
    "命令": "指令", "命令行": "命令列", "程序": "程式", "进程": "處理程序", "界面": "介面", "信息": "資訊", "屏幕": "螢幕", "内存": "記憶體",
    "硬盘": "硬碟", "磁盘": "磁碟", "加载": "載入", "缓冲": "緩衝", "缓冲区": "緩衝區", "帮助": "說明", "卸载": "解除安裝", "设备": "裝置", "设备链": "裝置鏈",
    "声音设备": "音訊裝置", "音频设备": "音訊裝置", "扫描": "掃描", "软件": "軟體", "硬件": "硬體", "网络": "網路", "链接": "連結", "链接片段": "連結片段",
    "服务器": "伺服器", "剪贴板": "剪貼簿", "双击": "按兩下", "单击": "按一下", "右键": "右鍵", "拖动": "拖曳", "拖拽": "拖曳", "悬停": "停留",
    "数据": "資料", "支持": "支援", "视图": "檢視", "刷新": "重新整理", "登录": "登入", "账号": "帳號", "质量": "品質", "实时": "即時", "离线": "離線",
    "自定义": "自訂", "预设": "預設音色", "音色预设": "音色", "勾选": "勾選", "推子": "推桿", "踩镲": "腳踏鈸", "军鼓": "小鼓", "底鼓": "大鼓",
    "吊镲": "碎音鈸", "叮叮镲": "點點鈸", "通鼓": "中鼓", "贝斯": "貝斯", "拍手": "拍手", "鼓边": "鼓邊", "声像": "聲像", "自动化": "自動化",
    "占用": "占用", "三连音": "三連音", "采样器": "取樣器", "包络": "包絡", "滤波器": "濾波器", "谐波": "諧波", "失真": "失真", "激活": "啟用", "启用": "啟用",
    "回车": "Enter", "空格": "空白鍵", "空格键": "空白鍵", "优化": "最佳化", "创建": "建立", "新建": "新增", "退出": "結束", "选项": "選項", "拷贝": "複製",
    "后台": "背景", "出错": "發生錯誤", "日志": "記錄檔", "许可证": "授權條款", "字符": "字元", "字节": "位元組", "代码": "程式碼", "端口": "連接埠",
    "里": "裡", "面板": "面板", "图标": "圖示", "全屏": "全螢幕", "显示器": "顯示器", "驱动": "驅動程式", "驱动程序": "驅動程式", "干湿比": "乾濕比", "干声": "乾聲", "和弦": "和弦", "弦": "弦",
    "点击": "點擊", "响应": "回應", "崩溃": "當機", "这台": "這台", "一台": "一台", "混音台": "混音台", "台": "台", "弗里吉亚": "弗里吉亞", "欧几里得": "歐幾里得",
    "标签": "標籤", "关键词": "關鍵字", "对话": "對話", "模型": "模型", "本地": "本機", "本机": "本機", "电脑键盘": "電腦鍵盤", "键盘": "鍵盤", "回放": "播放",
    "像素": "像素", "克制": "克制", "图像": "圖像", "激光": "雷射", "查找": "尋找", "平台": "平台", "权限": "權限", "映射": "對應", "绑定": "綁定", "类型": "類型",
    "镲": "鈸", "开镲": "開鈸", "着": "著", "账户": "帳戶", "账": "帳", "指针": "指標", "充值": "儲值", "占": "占", "反馈": "回授", "网上": "網路上", "用户": "使用者",
    "弦乐": "弦樂", "拨弦": "撥弦", "管弦": "管弦", "琴弦": "琴弦", "单弦": "單弦", "二弦": "二弦", "台阶": "階梯", "扩展": "擴充",
    # Already Traditional: must stay when a text is converted a second time
    "襯托": "襯托", "歐幾里得": "歐幾里得", "命令列": "命令列", "處理程序": "處理程序", "托盤": "托盤", "弗里吉亞": "弗里吉亞",
}
# OpenCC knows these for other fields, where they mean something else.
NOT = {"导入", "变量", "通道", "数组", "对象", "函数", "循环", "接口", "访问", "过程", "全局", "项目", "行", "列", "元素", "信号", "智能", "参数", "字段", "算法", "模拟", "数字", "集成", "交互", "渲染", "回调", "队列", "地址", "台球", "串行", "并行", "主板", "光标", "宏", "指针", "文档", "字体", "打印"}


def own_texts():
    texts = set()
    for path in sorted(list((ROOT / "src").rglob("*.cpp")) + list((ROOT / "src").rglob("*.h")) + list((ROOT / "src").rglob("*.mm"))):
        if path.name == "Gallery.cpp":
            continue
        for line in path.read_text(encoding="utf-8").splitlines():
            for literal in re.findall(r'"((?:[^"\\]|\\.)*)"', line.split(" // ")[0]):
                if HAN.search(literal):
                    texts.add(literal)
    return sorted(texts)


def dictionary(name):
    folder = Path(opencc.__file__).parent / "dictionary"
    for line in (folder / name).read_text(encoding="utf-8").splitlines():
        if "\t" in line:
            source, target = line.split("\t")
            yield source, target.split(" ")[0]


def convert(text, table, longest):
    out, i = "", 0
    while i < len(text):
        for n in range(min(longest, len(text) - i), 0, -1):
            if text[i:i + n] in table:
                out += table[text[i:i + n]]
                i += n
                break
        else:
            out += text[i]
            i += 1
    return out


def main():
    texts = own_texts()
    everything = "\n".join(texts)
    variants = dict(dictionary("TWVariants.txt"))
    taiwan = lambda s: "".join(variants.get(c, c) for c in s)
    characters = {source: taiwan(target) for source, target in dictionary("STCharacters.txt") if len(source) == 1}
    table = dict(characters)
    for source, target in dictionary("STPhrases.txt"):
        if len(source) > 1 and source in everything:
            table[source] = taiwan(target)
    # Terms of computing. Their left side is already Traditional.
    back = {}
    for source in dictionary("TSCharacters.txt"):
        back[source[0]] = source[1]
    for source, target in dictionary("TWPhrases.txt"):
        simple = "".join(back.get(c, c) for c in source)
        if len(simple) > 1 and simple in everything and simple not in NOT:
            table[simple] = taiwan(target)
    table.update(TERMS)
    # What the parts say anyway needs no entry of its own.
    for source in sorted((s for s in table if len(s) > 1), key=len):
        rest = {k: v for k, v in table.items() if k != source}
        if source not in TERMS and convert(source, rest, len(source)) == table[source]:
            # Only when nothing longer that begins inside could catch a part of it.
            del table[source]
    table = {k: v for k, v in table.items() if k != v or len(k) > 1}

    lines = ["# Simplified to Traditional Chinese (Taiwan). Made by tools/lang/make_traditional.py; do not edit.",
             "# Contains data of OpenCC, https://github.com/BYVoid/OpenCC, Apache License 2.0."]
    lines += [f"{k}\t{v}" for k, v in sorted(table.items(), key=lambda e: (-len(e[0]), e[0]))]
    (ROOT / "assets" / "lang" / "zh-Hant.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    longest = max(map(len, table))
    if "--list" in sys.argv:
        for t in texts:
            print(f"{t}\n    {convert(t, table, longest)}")
    again = [t for t in texts if convert(convert(t, table, longest), table, longest) != convert(t, table, longest)]
    print(f"{len(table)} entries, {sum(len(k) > 1 for k in table)} of them phrases, for {len(texts)} texts; {len(again)} change when converted twice", file=sys.stderr)
    for t in again[:40]:
        once = convert(t, table, longest)
        print("  twice:", once, "->", convert(once, table, longest), file=sys.stderr)


if __name__ == "__main__":
    main()
