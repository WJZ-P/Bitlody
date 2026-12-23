"""Builds the web page of Bitlody: one folder per language, from template.html and text/*.json.

    python3 site/build.py [folder]      default: build/site

Only the standard library is needed. With fonttools and brotli installed (the Pages workflow does that) the
page also gets the rounded font of the application, cut down to the characters each language uses.
"""
import hashlib
import html
import io
import json
import re
import shutil
import struct
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO_FOLDER = HERE.parent
SITE = "https://wjz-p.github.io/Bitlody/"
REPO = "https://github.com/WJZ-P/Bitlody"

# language: folder, name in the menu, language of the screenshots, README
LANGUAGES = {
    "zh-CN": ("", "简体中文", "zh", "README.md"),
    "zh-TW": ("zh-tw/", "繁體中文", "hant", "README.zh-TW.md"),
    "en": ("en/", "English", "en", "README.en.md"),
    "ja": ("ja/", "日本語", "en", "README.ja.md"),
}
# The font has Chinese shapes and lacks some Japanese characters, so Japanese uses the fonts of the system.
ROUNDED = ("zh-CN", "zh-TW", "en")

# Runs before anything is drawn: the first visit goes to the language of the browser, later ones to the last choice.
REDIRECT = """<script>(function(){try{var c=localStorage.getItem('language');if(!c){var l=(navigator.language||'').toLowerCase();
c=l.indexOf('zh')===0?(/tw|hk|mo|hant/.test(l)?'zh-TW':'zh-CN'):l.indexOf('ja')===0?'ja':l?'en':'zh-CN'}
var f={'zh-TW':'zh-tw/','en':'en/','ja':'ja/'}[c];if(f)location.replace(f+location.hash)}catch(e){}})()</script>"""


def flatten(value, prefix=""):
    if isinstance(value, dict):
        for key, inner in value.items():
            yield from flatten(inner, f"{prefix}{key}.")
    else:
        yield prefix[:-1], value


def sprite_sheet(path, names):
    """All frames of the named sprites side by side, as a PNG."""
    palette, frames, name, rows = {}, {}, None, []
    section = ""

    def finish():
        if rows:
            frames.setdefault(name, []).append(list(rows))
            rows.clear()

    for line in path.read_text(encoding="utf-8").splitlines():
        if line.startswith(";"):
            continue
        if line.startswith("@"):
            finish()
            section = line.split()[0]
            name = line.split()[1] if section == "@sprite" else None
        elif not line.strip():
            finish()
        elif section == "@palette":
            key, colour = line.split()[:2]
            palette[key] = bytes.fromhex(colour[1:7]) + b"\xff"
        elif name:
            rows.append(line)
    finish()
    chosen = [frame for wanted in names for frame in frames[wanted]]
    height, width = len(chosen[0]), sum(len(frame[0]) for frame in chosen)
    data = b"".join(b"\0" + b"".join(palette.get(c, b"\0\0\0\0") for frame in chosen for c in frame[y]) for y in range(height))

    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(data, 9)) + chunk(b"IEND", b""))


def cut_font(source, characters, target):
    from fontTools import subset
    from fontTools.ttLib import TTFont

    font = TTFont(io.BytesIO(zlib.decompress(source.read_bytes()[8:])))
    options = subset.Options(flavor="woff2", layout_features=["kern", "liga", "palt"])
    cutter = subset.Subsetter(options)
    cutter.populate(text=characters)
    cutter.subset(font)
    font.flavor = "woff2"
    font.save(target)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else REPO_FOLDER / "build" / "site"
    out.mkdir(parents=True, exist_ok=True)
    template = (HERE / "template.html").read_text(encoding="utf-8")
    for name in ("style.css", "app.js"):
        shutil.copy(HERE / name, out / name)
    shutil.copytree(HERE / "img", out / "img", dirs_exist_ok=True)
    (out / "img" / "cat.png").write_bytes(sprite_sheet(
        REPO_FOLDER / "assets/sprites/moods.sprites",
        ["cat24_idle", "cat24_listening", "cat24_working", "cat24_happy", "cat24_sleeping"]))
    version = hashlib.sha256((out / "style.css").read_bytes() + (out / "app.js").read_bytes()).hexdigest()[:8]

    try:
        import brotli  # noqa: F401
        import fontTools  # noqa: F401
        rounded = True
    except ImportError:
        rounded = False
        print("fonttools or brotli is missing: the page will use the fonts of the system")

    alternates = "\n".join(f'<link rel="alternate" hreflang="{code}" href="{SITE}{folder}">'
                           for code, (folder, *_) in LANGUAGES.items())
    alternates += f'\n<link rel="alternate" hreflang="x-default" href="{SITE}en/">'
    keys = None
    for code, (folder, _, shots, readme) in LANGUAGES.items():
        text = json.loads((HERE / "text" / f"{code}.json").read_text(encoding="utf-8"))
        words = dict(flatten(text))
        if keys is not None and set(words) != keys:
            raise SystemExit(f"{code}.json: keys differ from the first language: {sorted(set(words) ^ keys)}")
        keys = set(words)
        root = "../" if folder else "./"
        fonts = ""
        if rounded and code in ROUNDED:
            (out / "fonts").mkdir(exist_ok=True)
            shutil.copy(REPO_FOLDER / "assets/fonts/LICENSE-ResourceHanRounded.txt", out / "fonts")
            used = "".join(sorted(set("".join(words.values()) + "".join(map(chr, range(32, 127))))))
            if code == "en":  # quotation marks of a Chinese font are as wide as a character
                used = "".join(c for c in used if c not in "“”‘’…")
            for weight, file in ((400, "ui-regular"), (700, "ui-bold")):
                cut_font(REPO_FOLDER / f"assets/fonts/{file}.ttz", used, out / "fonts" / f"{file}-{code}.woff2")
                fonts += (f'@font-face{{font-family:Rounded;font-weight:{weight};font-display:swap;'
                          f'src:url({root}fonts/{file}-{code}.woff2) format("woff2")}}')
            fonts = f"<style>{fonts}</style>"
        values = {
            **words,
            "lang": code, "folder": folder, "root": root, "site": SITE, "repo": REPO, "shots": shots,
            "version": version, "fonts": fonts, "alternates": alternates,
            "redirect": "" if folder else REDIRECT,
            "guide": {"zh-CN": "USER_GUIDE.md", "zh-TW": "USER_GUIDE.zh-TW.md"}.get(code, "USER_GUIDE.en.md"),
            "readme": f"{REPO}/blob/main/{readme}",
            "languages": "".join(
                f'<option value="{other}" data-href="{root}{target}"{" selected" if other == code else ""}>{label}</option>'
                for other, (target, label, *_) in LANGUAGES.items()),
            "words": json.dumps({"rows": text["rows"], "demo": text["demo"], "look": text["look"], "hero": text["hero"]},
                                ensure_ascii=False).replace("</", "<\\/"),
        }

        def fill(match):
            value = values[match[1]]
            before = template[:match.start()]
            in_attribute = before.rfind("<") > before.rfind(">")
            return html.escape(re.sub(r"<[^>]+>", "", value)) if in_attribute and match[1] in words else value

        page = re.sub(r"\{\{([\w.]+)\}\}", fill, template)
        (out / folder).mkdir(parents=True, exist_ok=True)
        (out / folder / "index.html").write_text(page, encoding="utf-8")
        print(f"{code}: {out / folder / 'index.html'}")


if __name__ == "__main__":
    main()
