#include "api/server/StatusPage.h"

#include "api/server/ClientSetup.h"
#include "api/server/Text.h"

#include <cstddef>
#include <initializer_list>
#include <map>
#include <sstream>
#include <vector>

namespace bitlody::server {

namespace {

// The colours of the theme "slate" and its habits: soft corners, quick answers to the pointer, and pixels
// only in what moves.
constexpr const char* kStyle = R"css(
:root{color-scheme:dark;--window:#252e35;--panel:#333f48;--inset:#2a343c;--raised:#495863;--hover:#556672;--pressed:#3d4a54;--line:#212a30;--soft:#414f59;--text:#e6edf1;--dim:#afbdc6;--faint:#8b9ca7;--accent:#ffb36b;--on:#1f282e;--ai:#bba9f7;--good:#9bdda6;--quick:120ms cubic-bezier(.2,.8,.3,1)}
*{box-sizing:border-box}
body{margin:0;background:var(--window);color:var(--text);font:15px/1.6 "Segoe UI Variable Text","Segoe UI",-apple-system,"PingFang SC","Microsoft YaHei UI",sans-serif}
main{max-width:880px;margin:0 auto;padding:32px 20px 64px}
header{display:flex;align-items:center;gap:16px;margin-bottom:28px}
header svg{width:56px;height:56px;shape-rendering:crispEdges;flex:none}
header svg g+g{visibility:hidden}
h1{margin:0;font-size:24px;line-height:1.3}
h2{margin:0 0 4px;font-size:17px}
p{margin:0 0 14px;color:var(--dim)}
.state{display:flex;align-items:center;gap:8px;color:var(--dim);font-size:14px}
.dot{flex:none;width:9px;height:9px;margin:0 2px 0 4px;border-radius:50%;background:var(--good);box-shadow:0 0 0 4px #9bdda626}
.lang{flex:none;margin-left:auto}
section{background:var(--panel);border:1px solid var(--line);border-radius:6px;padding:20px;margin-bottom:16px;box-shadow:0 6px 18px #0a0e1240}
a{color:var(--accent)}
.key,.pick,summary{position:relative;overflow:hidden;cursor:pointer;user-select:none;transition:background var(--quick),transform var(--quick),color var(--quick),box-shadow var(--quick)}
.key,.pick{display:inline-block;border:0;border-radius:4px;background:var(--raised);color:var(--text);font:inherit;font-size:14px;line-height:1;padding:9px 13px;text-decoration:none;box-shadow:0 1px 0 #ffffff14 inset,0 2px 4px #0000002e}
.key:hover,.pick:hover{background:var(--hover);transform:translateY(-1px)}
.key:active,.pick:active{background:var(--pressed);transform:translateY(1px);box-shadow:none;transition-duration:40ms}
.pick[aria-selected=true]{background:var(--accent);color:var(--on)}
:focus-visible{outline:2px solid var(--accent);outline-offset:2px}
.picks{display:flex;flex-wrap:wrap;gap:8px;margin-bottom:14px}
.code{display:flex;align-items:flex-start;gap:10px;background:var(--inset);border:1px solid var(--line);border-radius:4px;padding:10px 10px 10px 14px}
pre{margin:0;padding:5px 0;flex:1;overflow-x:auto;font:13px/1.55 "Cascadia Mono",Consolas,Menlo,monospace;user-select:all}
code{font:13px Consolas,Menlo,monospace;color:var(--text)}
.note{margin:10px 0 0;font-size:14px}
input{width:100%;margin-bottom:12px;padding:10px 14px;border:1px solid var(--line);border-radius:18px;background:var(--inset);color:var(--text);font:inherit;transition:border-color var(--quick),box-shadow var(--quick)}
input:hover{border-color:var(--hover)}
input:focus{outline:0;border-color:var(--accent);box-shadow:0 0 0 3px #ffb36b33}
details{border-radius:4px}
summary{display:flex;align-items:baseline;gap:10px;padding:7px 10px;border-radius:4px;list-style:none}
summary::-webkit-details-marker{display:none}
summary:hover{background:var(--soft)}
summary:active{background:var(--pressed);transition-duration:40ms}
summary code{color:var(--accent)}
summary span{color:var(--dim);font-size:14px}
.tag{margin-left:auto;padding:0 9px;border-radius:9px;background:#4b4a66;color:var(--ai)!important;font-size:12px!important}
details>div{padding:2px 12px 12px 22px;color:var(--dim);font-size:14px;animation:open 160ms steps(5)}
details pre{white-space:pre-wrap;color:var(--dim);user-select:text}
@keyframes open{from{opacity:0;transform:translateY(-6px)}}
[hidden]{display:none!important}
.bit{position:absolute;width:4px;height:4px;pointer-events:none;background:currentColor}
@media(prefers-reduced-motion:reduce){*{transition:none!important;animation:none!important}}
)css";

// Copying, choosing a client, searching, and the pixels that jump away from a click.
constexpr const char* kScript = R"js(
const all=s=>[...document.querySelectorAll(s)],calm=matchMedia('(prefers-reduced-motion:reduce)').matches;
addEventListener('pointerdown',e=>{const t=e.target.closest('.key,.pick,summary');if(!t||calm)return;
const r=t.getBoundingClientRect();for(let i=0;i<14;i++){const b=document.createElement('i'),a=i/14*6.283,d=14+i%3*11;b.className='bit';
b.style.left=Math.round((e.clientX-r.left)/4)*4+'px';b.style.top=Math.round((e.clientY-r.top)/4)*4+'px';t.append(b);
b.animate([{transform:'none',opacity:.8},{transform:`translate(${Math.round(Math.cos(a)*d/4)*4}px,${Math.round(Math.sin(a)*d/4)*4}px)`,opacity:0}],{duration:200+i%3*50,easing:'steps(6,end)'}).onfinish=()=>b.remove()}});
all('.pick').forEach(p=>p.addEventListener('click',()=>{all('.pick').forEach(o=>o.setAttribute('aria-selected',o===p));all('.client').forEach(c=>c.hidden=c.id!=='for-'+p.dataset.id)}));
all('[data-copy]').forEach(b=>b.addEventListener('click',async()=>{const text=b.parentElement.querySelector('pre'),was=b.textContent;
try{await navigator.clipboard.writeText(text.textContent)}catch{getSelection().selectAllChildren(text);document.execCommand('copy')}
b.textContent=b.dataset.copy;setTimeout(()=>b.textContent=was,1400)}));
const find=document.querySelector('input');find.addEventListener('input',()=>{const words=find.value.toLowerCase().split(/\s+/);all('details').forEach(d=>d.hidden=!words.every(w=>d.dataset.words.includes(w)))});
const cat=document.querySelector('header svg');if(cat&&!calm){const f=[...cat.querySelectorAll('g')];let n=0,t=0;
cat.parentElement.addEventListener('pointerenter',()=>{clearInterval(t);t=setInterval(()=>{n=(n+1)%f.length;f.forEach((g,i)=>g.style.visibility=i===n?'visible':'hidden')},180)});
cat.parentElement.addEventListener('pointerleave',()=>clearInterval(t))}
)js";

std::string escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '&') out += "&amp;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

// The cat from assets/sprites as SVG, one group per frame. Neighbouring pixels of a colour become one bar.
std::string mascot() {
    std::istringstream lines(textAsset("mascot.sprites"));
    std::map<char, std::string> colours;
    std::string out, line;
    int row = -1;
    bool palette = false;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == ';') continue;
        if (line[0] == '@') {
            palette = startsWith(line, "@palette");
            row = 0;
        } else if (palette) {
            if (line.size() >= 9 && line[2] == '#') colours[line[0]] = line.substr(2, 7);
        } else if (row >= 0) {
            if (row % 16 == 0) out += row == 0 ? "<g>" : "</g><g>";
            for (std::size_t x = 0; x < line.size();) {
                std::size_t end = x + 1;
                while (end < line.size() && line[end] == line[x]) ++end;
                if (const auto c = colours.find(line[x]); c != colours.end())
                    out += "<path fill=\"" + c->second + "\" d=\"M" + std::to_string(x) + " " + std::to_string(row % 16) + "h" + std::to_string(end - x) + "v1h-" + std::to_string(end - x) + "z\"/>";
                x = end;
            }
            ++row;
        }
    }
    return out.empty() ? out : "<svg viewBox=\"0 0 16 16\" aria-hidden=\"true\">" + out + "</g></svg>";
}

}  // namespace

HttpAnswer statusPage(const Core& core, const HttpRequest& request) {
    const std::string asked = request.query("lang");
    const bool zh = startsWith(lowerCase(asked.empty() ? request.header("Accept-Language") : asked), "zh");
    const auto tr = [zh](const char* english, const char* chinese) { return std::string(zh ? chinese : english); };
    const std::string nonce = randomHex(12), port = std::to_string(core.port.load());
    const std::string copy = "<button class=\"key\" data-copy=\"" + tr("Copied", "已复制") + "\">" + tr("Copy", "复制") + "</button>";

    std::string html = std::string("<!doctype html><html lang=\"") + (zh ? "zh-CN" : "en") + "\"><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>Bitlody</title><style nonce=\"" + nonce + "\">" + kStyle
                       + "</style></head><body><main><header>" + mascot() + "<div><h1>Bitlody</h1><div class=\"state\"><span class=\"dot\"></span>" + tr("Running", "正在运行") + " · " BITLODY_VERSION " · 127.0.0.1:" + port
                       + "</div></div><a class=\"key lang\" href=\"/?lang=" + (zh ? "en\">English" : "zh\">中文") + "</a></header>";

    html += "<section><h2>" + tr("Connect an AI", "连接 AI") + "</h2><p>" + tr("Choose your program. It finds Bitlody by itself, and starts it when it is closed.", "选择你使用的程序。它会自动找到 Bitlody，没有打开时也会把它启动。") + "</p><div class=\"picks\" role=\"tablist\">";
    std::string clients;
    const auto cli = cliNextTo(juce::File::getSpecialLocation(juce::File::currentExecutableFile));
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory);
    for (const auto& id : clientIds()) {
        const auto s = clientSetup(id, cli, home);
        if (!s) continue;
        const bool first = clients.empty();
        html += "<button class=\"pick\" role=\"tab\" data-id=\"" + s->id + "\" aria-selected=\"" + (first ? "true" : "false") + "\">" + escaped(s->title) + "</button>";
        clients += "<div class=\"client\" role=\"tabpanel\" id=\"for-" + s->id + "\"" + (first ? "" : " hidden") + "><p>"
                   + (s->command.empty() ? tr("Add this to ", "把下面的内容加入 ") + "<code>" + escaped(fromJuce(s->files.front().getFullPathName())) + "</code>" + tr(":", "：") : tr("Run this in a terminal:", "在终端里运行：")) + "</p><div class=\"code\"><pre>"
                   + escaped(trimmed(s->command.empty() ? s->text : s->command)) + "</pre>" + copy + "</div><p class=\"note\">" + escaped(zh ? s->noteZh : s->note) + "</p></div>";
    }
    html += "</div>" + clients + "</section>";

    html += "<section><h2>" + tr("What AIs can do", "AI 能做什么") + "</h2><p>" + tr("Everything you can do, an AI can do too. ", "你能做的，AI 都能做。") + std::to_string(core.catalog.commands.size()) + tr(" commands; those marked \"tool\" are offered to it directly.", " 个命令，标有“工具”的会直接提供给 AI。")
            + "</p><input type=\"search\" placeholder=\"" + tr("Search commands", "搜索命令") + "\" aria-label=\"" + tr("Search commands", "搜索命令") + "\">";
    for (const bool tools : {true, false})
        for (const auto& c : core.catalog.commands) {
            if (c.tool != tools) continue;
            html += "<details data-words=\"" + escaped(lowerCase(c.name + " " + c.title + " " + c.titleZh + " " + c.description)) + "\"><summary><code>" + c.name + "</code><span>" + escaped(zh && !c.titleZh.empty() ? c.titleZh : c.title) + "</span>"
                    + (c.tool ? "<span class=\"tag\">" + tr("tool", "工具") + "</span>" : "") + "</summary><div>" + escaped(c.description) + (c.params.empty() ? "" : "<pre>" + escaped(c.params) + "</pre>") + "</div></details>";
        }
    html += "</section>";

    html += "<section><h2>" + tr("For your own programs", "给自己的程序用") + "</h2><p>" + tr("The easiest way is the command line, in the folder of Bitlody:", "最简单的办法是用命令行工具，它和 Bitlody 在同一个文件夹：") + "</p><div class=\"code\"><pre>bitlody-cli list\nbitlody-cli call app_status</pre>" + copy + "</div><p class=\"note\">"
            + tr("Over HTTP: ", "也可以用 HTTP：") + "<code>POST /rpc</code> " + tr("runs commands (JSON-RPC 2.0), ", "运行命令（JSON-RPC 2.0），") + "<code>GET /events</code> " + tr("tells what happens, ", "推送正在发生的事，") + "<code>POST /mcp</code> " + tr("is for AI clients. They need the token from the file ", "供 AI 客户端使用。它们需要设置文件夹里 ") + "<code>api-token</code>"
            + tr(" in the settings folder, as <code>Authorization: Bearer ...</code>.", " 文件中的令牌，以 <code>Authorization: Bearer ...</code> 的形式发送。") + "</p></section>";

    html += std::string("</main><script nonce=\"") + nonce + "\">" + kScript + "</script></body></html>";
    HttpAnswer a;
    a.type = "text/html; charset=utf-8";
    a.body = std::move(html);
    a.headers = {{"Cache-Control", "no-store"},
                 {"Content-Security-Policy", "default-src 'none'; style-src 'nonce-" + nonce + "'; script-src 'nonce-" + nonce + "'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'"},
                 {"X-Content-Type-Options", "nosniff"}, {"Referrer-Policy", "no-referrer"}};
    return a;
}

}  // namespace bitlody::server
