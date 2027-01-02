#!/usr/bin/env python3
"""Build the Born language website into website/dist/.

Static, no dependencies (Python stdlib only). Tutorial, spec,
limitations and changelog pages are rendered from the markdown docs
in the repo root, so the site stays in sync with the docs: edit the
.md file, re-run this script, redeploy.

    python3 website/build.py
"""
import html
import json
import os
import re
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SITE = os.path.join(ROOT, "website")
DIST = os.path.join(SITE, "dist")
GITHUB = "https://github.com/nardjay/born-language"
VERSION = "3.3.0"

# ---------------------------------------------------------------- css/js


CSS = """
:root{color-scheme:dark;--bg:#121110;--surface:#1a1917;--code:#0d0c0b;
--line:#2b2926;--text:#ece9e2;--muted:#a39d94;--faint:#7d776e;
--accent:#e08a2e;--accent-dim:#b96f1e}
*{box-sizing:border-box}html{scroll-behavior:smooth;overflow-x:hidden}
img,svg{max-width:100%}
body{margin:0;background:var(--bg);color:var(--text);overflow-x:hidden;
overflow-wrap:break-word;
font:16.5px/1.65 -apple-system,"Segoe UI",Roboto,Helvetica,Arial,sans-serif;
-webkit-font-smoothing:antialiased}
a{color:var(--accent);text-decoration:none}a:hover{text-decoration:underline}
.wrap{max-width:1080px;margin:0 auto;padding:0 24px;width:100%}
@media(max-width:480px){.wrap{padding:0 18px}}
header{border-bottom:1px solid var(--line)}
.nav{display:flex;align-items:center;gap:20px;height:60px;min-width:0}
.brand{min-width:0}
.brand{display:flex;align-items:center;gap:9px;font-weight:700;font-size:19px;color:var(--text)}
.brand:hover{text-decoration:none}.brand img{height:30px;width:auto}
.ver{font-size:12.5px;color:var(--muted);border:1px solid var(--line);
border-radius:4px;padding:1px 8px;font-weight:600}
.links{display:flex;gap:20px;margin-left:auto;align-items:center}
.links a{color:var(--muted);font-size:15px}
.links a.on{color:var(--text);font-weight:600}
.links a:hover{color:var(--text);text-decoration:none}
.burger{display:none;margin-left:auto;background:none;border:1px solid var(--line);
border-radius:6px;color:var(--text);width:40px;height:36px;cursor:pointer;padding:7px}
.burger svg{width:100%;height:100%}
@media(max-width:780px){.burger{display:block}
.links{display:none;position:absolute;top:60px;left:0;right:0;z-index:20;
flex-direction:column;align-items:flex-start;gap:0;background:var(--bg);
border-bottom:1px solid var(--line);padding:6px 24px 14px}
.links.open{display:flex}.links a{padding:9px 0;width:100%;font-size:16px}}
.hero{padding:72px 0 56px;border-bottom:1px solid var(--line)}
.hero-grid{display:grid;grid-template-columns:minmax(0,1.05fr) minmax(0,.95fr);gap:48px;align-items:center}
.hero-grid>*,.split>*,.doc>*{min-width:0}
@media(max-width:880px){.hero-grid{grid-template-columns:minmax(0,1fr);gap:32px}.hero{padding:48px 0 40px}}
.eyebrow{font-size:13px;font-weight:700;letter-spacing:.09em;text-transform:uppercase;
color:var(--accent);margin:0 0 16px}
.hero h1{font-size:clamp(38px,5.6vw,56px);line-height:1.08;margin:0 0 18px;
letter-spacing:-1px;font-weight:750}
.hero p.lead{font-size:19px;color:var(--muted);margin:0 0 28px;max-width:520px}
.btns{display:flex;gap:12px;flex-wrap:wrap}
.btn{display:inline-flex;align-items:center;gap:8px;padding:11px 20px;border-radius:6px;
font-weight:650;font-size:15.5px;border:1px solid var(--line);color:var(--text)}
.btn:hover{text-decoration:none;border-color:var(--faint)}
.btn.primary{background:var(--accent);border-color:var(--accent);color:#171310}
.btn.primary:hover{background:#eb9a45}
.btn svg{width:16px;height:16px}
.facts{display:flex;flex-wrap:wrap;margin-top:52px;border-top:1px solid var(--line)}
.fact{flex:1 1 140px;min-width:0;padding:16px 18px 4px 0}
.fact b{display:block;font-size:21px;font-weight:700}
.fact span{color:var(--muted);font-size:13.5px;line-height:1.45;display:block;margin-top:2px}
section{padding:56px 0;border-bottom:1px solid var(--line)}
section:last-of-type{border-bottom:none}
section h2{font-size:30px;margin:0 0 10px;letter-spacing:-.5px;font-weight:720}
section .sub{color:var(--muted);margin:0 0 24px;max-width:700px}
section h3{font-size:19px;margin:28px 0 8px}
.split{display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);gap:48px;align-items:start}
@media(max-width:880px){.split{grid-template-columns:minmax(0,1fr);gap:24px}}
.split p{color:var(--muted);margin:0 0 14px}
.split p strong{color:var(--text)}
.why{padding:40px 0;border-bottom:1px solid var(--line)}
.why:last-child{border-bottom:none;padding-bottom:8px}
.why h3{font-size:23px;margin:0 0 10px;letter-spacing:-.3px}
.codebox{background:var(--code);border:1px solid var(--line);
border-radius:8px;overflow:hidden;margin:0 0 16px;max-width:100%;min-width:0}
.codebox .bar{display:flex;align-items:center;gap:8px;padding:8px 14px;min-width:0;
overflow-wrap:anywhere;
border-bottom:1px solid var(--line);color:var(--faint);font-size:13px;
font-family:ui-monospace,Consolas,Menlo,monospace}
.copy{margin-left:auto;background:none;border:1px solid var(--line);color:var(--muted);
border-radius:5px;padding:3px 10px;font-size:12.5px;cursor:pointer;font-family:inherit}
.copy:hover{color:var(--text);border-color:var(--faint)}
pre{margin:0;padding:16px;overflow-x:auto;max-width:100%;
font:14px/1.62 ui-monospace,Consolas,Menlo,monospace;-webkit-overflow-scrolling:touch}
code{font-family:ui-monospace,Consolas,Menlo,monospace;font-size:.92em}
p code,li code,td code{background:var(--surface);border:1px solid var(--line);
border-radius:4px;padding:0 5px;font-size:.88em;overflow-wrap:anywhere}
a{overflow-wrap:anywhere}
.tok-k{color:#e0a458;font-weight:600}.tok-s{color:#a8b87e}.tok-n{color:#d08a6a}
.tok-c{color:#6e675e;font-style:italic}.tok-t{color:#c9c2b4}.tok-f{color:#ece9e2}
table{border-collapse:collapse;width:100%;max-width:100%;margin:8px 0 16px;font-size:15px;
display:block;overflow-x:auto;-webkit-overflow-scrolling:touch}
th,td{border-bottom:1px solid var(--line);padding:10px 14px 10px 0;text-align:left;white-space:nowrap}
th{color:var(--muted);font-size:13px;text-transform:uppercase;letter-spacing:.06em;font-weight:650}
td.win{color:#a8b87e;font-weight:650}
.stdlib{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(300px,100%),1fr));
column-gap:48px;margin-top:8px}
.stdlib div{padding:13px 0;border-bottom:1px solid var(--line);color:var(--muted);font-size:15px}
.stdlib code{color:var(--text);font-weight:650;background:none;border:none;padding:0}
.doc{display:grid;grid-template-columns:232px minmax(0,1fr);gap:44px;padding:40px 0 64px;align-items:start}
@media(max-width:860px){.doc{grid-template-columns:minmax(0,1fr);gap:20px}.toc{position:static!important;max-height:none}}
.toc{position:sticky;top:28px;font-size:14.5px;max-height:calc(100vh - 56px);overflow:auto}
.toc b{display:block;margin-bottom:10px;color:var(--faint);text-transform:uppercase;
font-size:12px;letter-spacing:.08em}
.toc a{display:block;color:var(--muted);padding:4px 0}
.toc a:hover{color:var(--text);text-decoration:none}
.toc a.l3{padding-left:14px;font-size:13.5px}
article{min-width:0;max-width:760px;width:100%}
article h1{font-size:34px;margin:0 0 16px;letter-spacing:-.5px;overflow-wrap:break-word}
article h2{font-size:24px;margin:40px 0 10px}
article h3{font-size:18.5px;margin:28px 0 8px}
article h2,article h3{scroll-margin-top:24px}
article p,article li{color:#d8d3c9}article ul,article ol{padding-left:24px}
article .codebox{margin:16px 0}
blockquote{border-left:3px solid var(--accent-dim);margin:16px 0;padding:2px 16px;color:var(--muted)}
hr{border:none;border-top:1px solid var(--line);margin:32px 0}
.search{width:100%;padding:11px 14px;border-radius:6px;border:1px solid var(--line);
background:var(--surface);color:var(--text);font-size:16px;margin:0 0 18px;font-family:inherit}
.search:focus{outline:2px solid var(--accent-dim);outline-offset:-1px}
.note{border:1px solid var(--line);border-left:3px solid var(--accent);
border-radius:6px;padding:16px 20px;margin:24px 0;color:var(--muted)}
.note strong{color:var(--text)}
footer{padding:32px 0 48px;color:var(--faint);font-size:14.5px}
footer .wrap{display:flex;gap:18px;flex-wrap:wrap;align-items:center}
footer nav{display:flex;gap:18px;margin-left:auto;flex-wrap:wrap;min-width:0}
@media(max-width:480px){.hero h1{font-size:34px}.hero p.lead{font-size:17.5px}
section h2{font-size:26px}article h1{font-size:29px}.fact{flex-basis:42%}
pre{font-size:13.5px;padding:14px}th,td{padding:9px 12px 9px 0}}
footer a{color:var(--muted)}
.pg-head{padding:44px 0 28px}
.pg-head h1{font-size:clamp(32px,5vw,44px);line-height:1.1;margin:0 0 14px;letter-spacing:-.8px}
.pg-head p{color:var(--muted);margin:0 0 10px;max-width:760px}
.pg-head p strong{color:var(--text)}
.pg{padding:0 0 56px}
.pg-toolbar{display:flex;gap:10px;flex-wrap:wrap;align-items:center;margin:0 0 14px}
.pg-toolbar label{color:var(--muted);font-size:14.5px;font-weight:600}
.pg-select{flex:1 1 190px;min-width:0;max-width:320px;padding:10px 12px;border-radius:6px;
border:1px solid var(--line);background:var(--surface);color:var(--text);
font:15px inherit}
.pg-select:focus,.pg-editor:focus,.pg-stdin:focus{outline:2px solid var(--accent-dim);outline-offset:-1px}
button.btn{font-family:inherit;cursor:pointer}
button.btn:disabled{opacity:.55;cursor:wait}
.pg-grid{display:grid;grid-template-columns:minmax(0,1.12fr) minmax(0,.88fr);gap:20px;align-items:start}
.pg-grid>*{min-width:0}
@media(max-width:880px){.pg-grid{grid-template-columns:minmax(0,1fr)}}
.pg-pane{border:1px solid var(--line);border-radius:8px;background:var(--code);overflow:hidden;min-width:0}
.pg-pane .bar{display:flex;align-items:center;gap:8px;padding:8px 14px;min-width:0;
border-bottom:1px solid var(--line);color:var(--faint);font-size:13px;
font-family:ui-monospace,Consolas,Menlo,monospace;overflow-wrap:anywhere}
.pg-editorwrap{display:flex;min-width:0}
.pg-gutter{flex:0 0 auto;padding:14px 10px 14px 14px;text-align:right;color:#57524b;
font:15px/1.6 ui-monospace,Consolas,Menlo,monospace;overflow:hidden;user-select:none;
border-right:1px solid var(--line);white-space:pre}
.pg-editor{flex:1 1 auto;min-width:0;width:100%;height:430px;resize:vertical;border:none;
background:transparent;color:var(--text);padding:14px;overflow:auto;
font:15px/1.6 ui-monospace,Consolas,Menlo,monospace;tab-size:2;white-space:pre}
.pg-stdinwrap{border-top:1px solid var(--line);padding:12px 14px}
.pg-stdinwrap label{display:block;color:var(--muted);font-size:13.5px;font-weight:600;margin:0 0 8px}
.pg-stdin{width:100%;min-width:0;resize:vertical;border:1px solid var(--line);border-radius:6px;
background:var(--surface);color:var(--text);padding:10px 12px;
font:15px/1.55 ui-monospace,Consolas,Menlo,monospace}
.pg-out{height:430px;overflow:auto;padding:14px;min-width:0}
.pg-status{font:13px/1.55 ui-monospace,Consolas,Menlo,monospace;color:var(--muted);
border-bottom:1px solid var(--line);padding:0 0 10px;margin:0 0 12px;overflow-wrap:anywhere}
.pg-label{font-size:12px;font-weight:700;letter-spacing:.07em;text-transform:uppercase;
color:var(--faint);margin:14px 0 6px}
.pg-label:first-of-type{margin-top:0}
.pg-pre{margin:0;padding:0;overflow:visible;white-space:pre-wrap;overflow-wrap:anywhere;
font:14.5px/1.6 ui-monospace,Consolas,Menlo,monospace;color:var(--text)}
.pg-pre.err{color:#e39a8a}
.pg-empty{color:var(--faint)}
.pg-note{margin-top:20px}
@media(max-width:480px){.pg-editor{height:340px;font-size:16px}
.pg-gutter{font-size:16px}.pg-out{height:320px}.pg-select{max-width:none}
.pg-toolbar .btn{flex:1 1 auto;justify-content:center}}
"""


JS = """
document.querySelector('.burger')?.addEventListener('click',()=>{
 document.querySelector('.links').classList.toggle('open')});
document.querySelectorAll('.copy').forEach(b=>b.addEventListener('click',async()=>{
 const t=b.closest('.codebox').querySelector('pre').innerText;
 try{await navigator.clipboard.writeText(t);b.textContent='Copied';
 setTimeout(()=>b.textContent='Copy',1400)}catch(e){b.textContent='Select + copy'}}));
const q=document.getElementById('docsearch');
if(q){const secs=[...document.querySelectorAll('article h2')].map(h=>{
 let els=[h],n=h.nextElementSibling;
 while(n&&n.tagName!=='H2'){els.push(n);n=n.nextElementSibling}
 return{els,text:els.map(e=>e.innerText).join(' ').toLowerCase()}});
 q.addEventListener('input',()=>{const v=q.value.trim().toLowerCase();
  secs.forEach(s=>{const show=!v||s.text.includes(v);
   s.els.forEach(e=>e.style.display=show?'':'none')})});}
"""

ICONS = {
 "bolt": '<path d="M13 2 4 14h6l-1 8 9-12h-6l1-8z" fill="currentColor"/>',
 "book": '<path d="M4 3h13a3 3 0 0 1 3 3v15H7a3 3 0 0 1-3-3V3zm3 15h13" fill="none" stroke="currentColor" stroke-width="2"/>',
 "code": '<path d="m8 6-6 6 6 6M16 6l6 6-6 6" fill="none" stroke="currentColor" stroke-width="2.4" stroke-linecap="round" stroke-linejoin="round"/>',
 "shield": '<path d="M12 3l8 3v6c0 5-3.5 8-8 9-4.5-1-8-4-8-9V6l8-3z" fill="none" stroke="currentColor" stroke-width="2"/>',
 "layers": '<path d="m12 3 9 5-9 5-9-5 9-5zm-9 9 9 5 9-5M3 17l9 5 9-5" fill="none" stroke="currentColor" stroke-width="2" stroke-linejoin="round"/>',
 "chip": '<rect x="7" y="7" width="10" height="10" rx="2" fill="none" stroke="currentColor" stroke-width="2"/><path d="M10 2v3M14 2v3M10 19v3M14 19v3M2 10h3M2 14h3M19 10h3M19 14h3" stroke="currentColor" stroke-width="2"/>',
 "dl": '<path d="M12 3v12m0 0 5-5m-5 5-5-5M4 21h16" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>',
 "gh": '<path d="M12 2a10 10 0 0 0-3.2 19.5c.5.1.7-.2.7-.5v-1.7c-2.8.6-3.4-1.2-3.4-1.2-.4-1.2-1.1-1.5-1.1-1.5-.9-.6.1-.6.1-.6 1 .1 1.5 1 1.5 1 .9 1.6 2.4 1.1 3 .9.1-.7.4-1.1.6-1.4-2.2-.2-4.6-1.1-4.6-4.9 0-1.1.4-2 1-2.7-.1-.2-.4-1.2.1-2.6 0 0 .8-.3 2.7 1a9.4 9.4 0 0 1 5 0c1.9-1.3 2.7-1 2.7-1 .5 1.4.2 2.4.1 2.6.6.7 1 1.6 1 2.7 0 3.8-2.4 4.7-4.6 4.9.4.3.7.9.7 1.9V21c0 .3.2.6.7.5A10 10 0 0 0 12 2z" fill="currentColor"/>',
}
def icon(name):
    return f'<svg viewBox="0 0 24 24" aria-hidden="true">{ICONS[name]}</svg>'

# ------------------------------------------------------- born highlighting

KEYWORDS = {"start","end","fun","ret","var","fix","out","ask","if","else",
 "for","in","while","break","continue","import","type","try","fail",
 "and","or","not","true","false"}
TYPES = {"int","float","bool","str","list","map"}

def highlight_born(code):
    out, i, n = [], 0, len(code)
    while i < n:
        c = code[i]
        if code.startswith("//", i):
            j = code.find("\n", i); j = n if j < 0 else j
            out.append(f'<span class="tok-c">{html.escape(code[i:j])}</span>'); i = j
        elif c == '"':
            j = i + 1
            while j < n and code[j] != '"':
                j += 2 if code[j] == "\\" else 1
            j = min(j + 1, n)
            out.append(f'<span class="tok-s">{html.escape(code[i:j])}</span>'); i = j
        elif c.isdigit():
            m = re.match(r"\d[\d_]*(\.\d+)?", code[i:])
            out.append(f'<span class="tok-n">{m.group(0)}</span>'); i += len(m.group(0))
        elif c.isalpha() or c == "_":
            m = re.match(r"[A-Za-z_]\w*", code[i:]); w = m.group(0)
            nxt = code[i + len(w):i + len(w) + 1]
            if w in KEYWORDS: cls = "tok-k"
            elif w in TYPES: cls = "tok-t"
            elif nxt == "(": cls = "tok-f"
            else: cls = ""
            out.append(f'<span class="{cls}">{w}</span>' if cls else w)
            i += len(w)
        else:
            out.append(html.escape(c)); i += 1
    return "".join(out)

def codebox(code, label="Born", lang="born"):
    body = highlight_born(code.rstrip("\n")) if lang == "born" else html.escape(code.rstrip("\n"))
    return (f'<div class="codebox"><div class="bar">{html.escape(label)}'
            f'<button class="copy" type="button">Copy</button></div>'
            f"<pre>{body}</pre></div>")

# ---------------------------------------------------------- markdown (lite)

LINK_MAP = {
 "README.md": "index.html", "TUTORIAL.md": "tutorial.html",
 "SPEC.md": "docs.html", "LIMITATIONS.md": "limitations.html",
 "CHANGELOG.md": "changelog.html", "SECURITY.md": "limitations.html#security",
 "STABILITY.md": "stability.html",
 "docs/STDLIB.md": "stdlib.html", "STDLIB.md": "stdlib.html",
 "docs/FAQ.md": "faq.html", "FAQ.md": "faq.html",
 "docs/TUTORIAL-FULL.md": "tutorial.html",
 "ROADMAP.md": f"{GITHUB}/blob/main/ROADMAP.md",
 "CONTRIBUTING.md": f"{GITHUB}/blob/main/CONTRIBUTING.md",
 "benchmarks/RESULTS.md": f"{GITHUB}/blob/main/benchmarks/RESULTS.md",
 "examples/": "examples.html", "examples": "examples.html",
 "LICENSE": f"{GITHUB}/blob/main/LICENSE",
}
def fix_link(url):
    if url.startswith(("http://", "https://", "#", "mailto:")):
        return url
    base, _, frag = url.partition("#")
    base = base.lstrip("./")
    if base in LINK_MAP:
        return LINK_MAP[base] + (("#" + frag) if frag and "#" not in LINK_MAP[base] else "")
    if base.startswith("examples/"):
        return "examples.html"
    return f"{GITHUB}/blob/main/{base}" + (("#" + frag) if frag else "")

def inline(s):
    s = html.escape(s)
    s = re.sub(r"`([^`]+)`", r"<code>\1</code>", s)
    s = re.sub(r"!\[([^\]]*)\]\(([^)]+)\)", "", s)  # images: logo already in header
    s = re.sub(r"\[([^\]]+)\]\(([^)]+)\)",
               lambda m: f'<a href="{fix_link(html.unescape(m.group(2)))}">{m.group(1)}</a>', s)
    s = re.sub(r"\*\*([^*]+)\*\*", r"<strong>\1</strong>", s)
    s = re.sub(r"(?<![\w*])\*([^*\n]+)\*(?![\w*])", r"<em>\1</em>", s)
    return s

def slug(s):
    s = re.sub(r"`([^`]*)`", r"\1", s)
    return re.sub(r"[^a-z0-9]+", "-", s.lower()).strip("-")

def render_md(text):
    """Returns (html, toc[(level, title, slug)])."""
    lines, out, toc, i = text.split("\n"), [], [], 0
    def is_table_row(l): return l.strip().startswith("|") and l.strip().endswith("|")
    while i < len(lines):
        line = lines[i]
        if line.startswith("```"):
            lang = line[3:].strip() or "text"; buf = []; i += 1
            while i < len(lines) and not lines[i].startswith("```"):
                buf.append(lines[i]); i += 1
            i += 1
            code = "\n".join(buf)
            born = lang in ("text", "born") and re.search(
                r"^(start|import|fun|var|fix|out|type|try)\b", code, re.M)
            label = {"sh": "Shell", "bat": "Windows", "text": "Born" if born else "Output"}.get(lang, lang)
            out.append(codebox(code, label, "born" if born else "text"))
        elif re.match(r"^#{1,4} ", line):
            lvl = len(line) - len(line.lstrip("#")); title = line[lvl + 1:].strip()
            sl = slug(title)
            if lvl in (2, 3): toc.append((lvl, re.sub(r"`", "", title), sl))
            out.append(f'<h{lvl} id="{sl}">{inline(title)}</h{lvl}>'); i += 1
        elif is_table_row(line) and i + 1 < len(lines) and re.match(r"^\|[\s:|-]+\|$", lines[i + 1].strip()):
            head = [c.strip() for c in line.strip().strip("|").split("|")]; i += 2; rows = []
            while i < len(lines) and is_table_row(lines[i]):
                rows.append([c.strip() for c in lines[i].strip().strip("|").split("|")]); i += 1
            th = "".join(f"<th>{inline(c)}</th>" for c in head)
            trs = "".join("<tr>" + "".join(f"<td>{inline(c)}</td>" for c in r) + "</tr>" for r in rows)
            out.append(f"<table><tr>{th}</tr>{trs}</table>")
        elif re.match(r"^\s*[-*] ", line) or re.match(r"^\s*\d+\. ", line):
            ordered = bool(re.match(r"^\s*\d+\. ", line)); items = []
            while i < len(lines) and (re.match(r"^\s*[-*] ", lines[i]) or
                                      re.match(r"^\s*\d+\. ", lines[i]) or
                                      (lines[i].startswith("  ") and lines[i].strip())):
                if re.match(r"^\s*([-*]|\d+\.) ", lines[i]):
                    items.append(re.sub(r"^\s*([-*]|\d+\.) ", "", lines[i]))
                else:
                    items[-1] += " " + lines[i].strip()
                i += 1
            tag = "ol" if ordered else "ul"
            out.append(f"<{tag}>" + "".join(f"<li>{inline(x)}</li>" for x in items) + f"</{tag}>")
        elif line.startswith("> "):
            buf = []
            while i < len(lines) and lines[i].startswith(">"):
                buf.append(lines[i].lstrip("> ").strip()); i += 1
            out.append(f"<blockquote>{inline(' '.join(buf))}</blockquote>")
        elif re.match(r"^---+$", line.strip()):
            out.append("<hr>"); i += 1
        elif not line.strip():
            i += 1
        else:
            buf = [line.strip()]; i += 1
            while i < len(lines) and lines[i].strip() and not re.match(
                    r"^(#{1,4} |```|\||> |\s*[-*] |\s*\d+\. |---+$)", lines[i]):
                buf.append(lines[i].strip()); i += 1
            out.append(f"<p>{inline(' '.join(buf))}</p>")
    return "\n".join(out), toc

# ------------------------------------------------------------------ pages

NAV = [("index.html", "Home"), ("tutorial.html", "Tutorial"),
       ("docs.html", "Docs"), ("stdlib.html", "Stdlib"),
       ("examples.html", "Examples"),
       ("playground.html", "Playground"),
       ("download.html", "Download"), ("faq.html", "FAQ"),
       ("limitations.html", "Limitations")]

def page(title, desc, body, active):
    links = "".join(
        f'<a href="{u}"{" class=on" if u == active else ""}>{t}</a>' for u, t in NAV)
    links += f'<a href="{GITHUB}">GitHub</a>'
    return f"""<!DOCTYPE html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<meta name="color-scheme" content="dark">
<title>{title}</title><meta name="description" content="{desc}">
<link rel="icon" href="born-icon.svg"><link rel="stylesheet" href="style.css">
</head><body>
<header><div class="wrap nav">
<a class="brand" href="index.html"><img src="born-logo.svg" alt="Born">Born</a>
<span class="ver">v{VERSION}</span>
<button class="burger" aria-label="Menu">{icon('code')}</button>
<nav class="links">{links}</nav></div></header>
{body}
<footer><div class="wrap"><span>Born {VERSION} — MIT license. Windows + Linux (x86-64), Android (ARM64), WebAssembly.</span>
<nav><a href="tutorial.html">Tutorial</a><a href="docs.html">Docs</a>
<a href="stdlib.html">Stdlib</a><a href="faq.html">FAQ</a>
<a href="examples.html">Examples</a><a href="playground.html">Playground</a>
<a href="download.html">Download</a>
<a href="limitations.html">Limitations</a><a href="stability.html">Stability</a><a href="changelog.html">Changelog</a>
<a href="{GITHUB}">GitHub</a></nav></div></footer>
<script src="site.js"></script></body></html>"""

HELLO = '''start
  var name = "Xay"
  var total = 0
  out "hello {name}"
  for i in 1..10
    total += i
  end
  out total
end'''

FIB = '''fun fib(n int) int
  if n < 2
    ret n
  end
  ret fib(n - 1) + fib(n - 2)
end

start
  var scores = [10, 20, 30]
  out "fib(10) = {fib(10)}"
  out "first score: {scores[0]}"
end'''

ERRS = """import fs

fun loadName(path str) str
  try
    ret fs.read(path)
  else err
    fail "cannot load name: {err}"
  end
end

start
  try
    out loadName("missing.txt")
  else err
    out "caught: {err}"
  end
end"""

BENCH = [  # verified 3.0.0, median of 11, AMD EPYC VM, size from stdin
 ("Recursive fib(32)", "1.53 ms", "7.66 ms", "0.20x"),
 ("Loop sum 50M", "16.05 ms", "32.12 ms", "0.50x"),
 ("Nested loops 3000x3000", "15.86 ms", "15.86 ms", "1.00x"),
 ("Call-heavy 20M calls", "164.70 ms", "164.75 ms", "1.00x"),
 ("List push/sum 2M", "16.22 ms", "32.31 ms", "0.50x"),
 ("Record access 1M", "64.75 ms", "64.57 ms", "1.00x"),
 ("String building", "32.25 ms", "164.63 ms", "0.20x"),
 ("Startup", "1.39 ms", "1.45 ms", "0.96x"),
 ("Compile the fib program", "8.07 ms", "114.58 ms", "0.07x"),
]


def home():
    rows = "".join(
        f'<tr><td>{n}</td><td>{b}</td><td>{c}</td>'
        f'<td class="{"win" if float(r[:-1]) < 1 else ""}">{r}</td></tr>'
        for n, b, c, r in BENCH)
    body = f"""
<div class="hero"><div class="wrap">
<div class="hero-grid"><div>
<p class="eyebrow">Born {VERSION} · Windows + Linux · Android · WebAssembly playground</p>
<h1>Readable code.<br>Native speed.</h1>
<p class="lead">Born compiles straight to native machine code — a Windows
<code>.exe</code> or a Linux executable on x86-64, a signed Android
APK on ARM64 (since 3.1.0) — or to a WebAssembly module
for the browser. No interpreter, no VM, no runtime to install. The
compiler and the runtime are written in Born itself.</p>
<div class="btns">
<a class="btn primary" href="download.html">Get started</a>
<a class="btn" href="playground.html">Try the playground</a>
<a class="btn" href="tutorial.html">Read the guide</a>
<a class="btn" href="{GITHUB}">{icon('gh')}GitHub</a></div>
</div><div>{codebox(HELLO, "hello.born")}</div></div>
<div class="facts">
<div class="fact"><b>0.20x</b><span>fib(32) time vs C (gcc -O2)</span></div>
<div class="fact"><b>283 / 284</b><span>tests pass, both compilers (1 UDP case sandbox-skipped)</span></div>
<div class="fact"><b>22.4 ms</b><span>for the Born compiler to compile the fib program (median)</span></div>
<div class="fact"><b>~26 KB</b><span>size of a small program</span></div>
<div class="fact"><b>Zero C</b><span>in shipped compiler and programs</span></div>
</div></div></div>

<section><div class="wrap">
<h2>Get started</h2>
<p class="sub">Download a release zip from
<a href="{GITHUB}/releases">GitHub Releases</a>, or build the compiler
from source. One command, one binary, nothing else to install
to write Born programs. New here? Start with the short
<a href="tutorial.html">Born Guide</a>.</p>
<div class="split"><div>
{codebox(f"git clone {GITHUB}.git\ncd born-language\n./build.sh            # Linux\nbuild.bat             # Windows", "Build the compiler", "text")}
</div><div>
{codebox("born build hello.born\n./hello               # Linux\nhello.exe             # Windows", "Compile and run", "text")}
</div></div>
<p class="sub" style="margin:4px 0 0">Details, requirements and the
full command list are on the <a href="download.html">download page</a>.
No install handy? The <a href="playground.html">playground</a> runs the
real Born compiler, compiled to WebAssembly, in your browser.</p>
</div></section>

<section><div class="wrap">
<h2>Why Born</h2>

<div class="why"><div class="split"><div>
<h3>It reads the way it runs</h3>
<p><strong>23 keywords. No semicolons, no braces.</strong> Every block
closes with <code>end</code>, a program is one <code>start</code> block,
and types are inferred where the compiler can tell. There is one way
to write each thing, so code written by a person and code written by
an AI look the same.</p>
<p>Lists, maps and records are built in. Strings interpolate with
<code>{{name}}</code>. Input is <code>ask</code>.</p>
</div><div>{codebox(FIB, "fib.born")}</div></div></div>

<div class="why"><div class="split"><div>
<h3>Errors are handled where they happen</h3>
<p>A failing library call inside <code>try</code> jumps to the
<code>else</code> block with the message in <code>err</code>.
<code>fail</code> raises your own. Nothing fails silently, and a
compile error names the file, line and exact problem.</p>
<p>Bounds are checked, division by zero is caught, and unbounded
recursion ends in a clean stack-overflow error instead of a crash.</p>
</div><div>{codebox(ERRS, "errors.born")}</div></div></div>

<div class="why">
<h3>Native speed, measured honestly</h3>
<p class="sub">Median of 11 runs, AMD EPYC Linux VM, workload size from
stdin so nothing is pre-computed, outputs verified. Lower is faster.
Born is at or ahead of C on every workload here, including recursive
fib — the last loss, closed in 2.3.0 by expanding small pure recursive
functions and sharing identical pure subcalls within a statement.
No memo table, no benchmark special-casing. Record access is parity
(64.75 vs 64.57 ms, inside the VM's roughly 16 ms timing slices);
string building is fast because the garbage collector reuses freed
buffers.</p>
<table><tr><th>Workload</th><th>Born 3.0.0 (measured)</th><th>C (gcc -O2)</th><th>Born / C</th></tr>
{rows}</table>
<p class="sub" style="margin:0">Compiling the entire Born compiler
with itself takes about 2.34 s. The one losing row is the
constant-size loop10m (3.54 ms vs C 1.49 ms), where gcc folds the
known sum at compile time instead of running the loop. A stress program
making 42M allocations with about 82 KB live holds its heap flat at
about 8.5 MiB; the old arena died out-of-memory on it.</p>
</div>

<div class="why"><div class="split"><div>
<h3>Libraries do not collide</h3>
<p>Since 2.8.0 a module can be imported as a namespace: only its
<code>pub</code> names are visible, through the alias. Two packages
can both export <code>describe</code> and never clash. Packages are
registry names, git URLs, or local paths in a
<code>born.toml</code>, fetched into a cache and pinned by commit
and SHA-256 hash in <code>born.lock</code>. Since 2.14.0
<code>born add mathx</code> and <code>born search math</code>
resolve through one JSON registry index — no server, no account —
and write an ordinary git dependency. Installing never runs
package code.</p>
</div><div>{codebox('import "mathx"\nimport "textx"\n\nstart\n  out mathx.describe(21)\n  out textx.describe(21)\nend', "main.born")}</div></div></div>

<div class="why"><div class="split"><div>
<h3>Editor support built in</h3>
<p>Since 2.9.0 the compiler is also a language server:
<code>born lsp</code> gives diagnostics from the real checker as
you type, completion, hover, go-to-definition across imports and
packages, document symbols and formatting. It is written in Born,
like the rest of the compiler. A VS Code extension with
highlighting, snippets and a zero-dependency client is in
<code>editors/vscode/</code> in the repo and release zip.</p>
</div><div>{codebox("born lsp   # Language Server Protocol on stdio\n# diagnostics, completion, hover, definition,\n# symbols, formatting -- from the real checker", "Editor support", "text")}</div></div></div>

<div class="why"><div class="split"><div>
<h3>A debugger built in</h3>
<p>Since 2.12.0 <code>born debug main.born</code> runs your program
under an interactive debugger written in Born: breakpoints (line,
<code>file:line</code>, function, or conditional) that hit before
the line executes, <code>step</code>/<code>next</code>/<code>finish</code>,
<code>print</code> over locals and globals, backtrace and source
listing. An uncaught <code>fail</code> or checked runtime error
stops with the failing frame ready to inspect.
<code>born build --debug</code> writes an instrumented executable
plus <code>.bdbg</code> JSON debug info; release builds are
unchanged.</p>
</div><div>{codebox("$ born debug examples/debug.born\n(born-debug) break 23\nBreakpoint 1 at examples/debug.born:23\n(born-debug) run\nStopped: breakpoint 1 at examples/debug.born:23 in start\n(born-debug) print total\ntotal = 0\n(born-debug) step\nStopped: step at examples/debug.born:16 in add\n(born-debug) bt\n#0 add at examples/debug.born:16\n#1 start at examples/debug.born:23", "Debugger", "text")}</div></div></div>

<div class="why"><div class="split"><div>
<h3>Written in itself</h3>
<p>The compiler is Born. The runtime inside every Born program is
Born. <strong>Stage 2 and stage 3 builds are byte-identical</strong> —
the compiler reproduces itself exactly.</p>
<p>A C++ bootstrap remains for one job: building the Born compiler
the very first time, on a machine with no Born binary yet. Shipped
programs contain no C-compiled code.</p>
</div><div>{codebox("./build.sh                  # stage 0: bootstrap\n./born build src-born/main.born -o born-born\n./born-born build src-born/main.born -o born-born2\n./born-born2 build src-born/main.born -o born-born3\ncmp born-born2 born-born3   # identical", "Bootstrap proof", "text")}</div></div></div>
</div></section>

<section><div class="wrap">
<h2>Standard library</h2>
<p class="sub">Imported per file, nothing loaded that you did not ask
for. All 276 public functions are documented with an example in
the <a href="stdlib.html">standard library reference</a>,
generated from the compiler's own signature table. On the
WebAssembly target, <code>net</code>/<code>gui</code>/
<code>thread</code>/<code>server</code>/<code>audio</code>/
<code>notify</code>/<code>ffi</code>/<code>socket</code> are
unsupported (compile error); the rest run in the browser
playground.</p>
<div class="stdlib">
<div><code>fs</code> — read, write and append files, byte-exact IO</div>
<div><code>net</code> — HTTP and HTTPS, certificates verified, redirects, IPv6</div>
<div><code>json</code> — parse and build JSON</div>
<div><code>str</code> — split, join, trim, replace, search</div>
<div><code>math</code> / <code>time</code> — numbers, clocks, sleep</div>
<div><code>os</code> — arguments, environment, exit codes, run/capture processes, raw stdin/stdout</div>
<div><code>bit</code> — bitwise operations</div>
<div><code>gc</code> — garbage collector control and heap statistics</div>
<div><code>gui</code> — dark window: widgets, row/col layout, BMP/PNG images, menus, timers, pixel canvas (desktop and Android)</div>
<div><code>thread</code> — real OS threads: spawn/join, mutexes, channels</div>
<div><code>server</code> — HTTP/1.1 and HTTPS server, dual-stack IPv6+IPv4, keep-alive, strict size limits</div>
<div><code>crypto</code> — SHA-256/HMAC, OS random bytes, hex/base64 (3.2.0)</div>
<div><code>db</code> — embedded persistent store, binary-safe, CRC-checked (3.2.0)</div>
<div><code>regex</code> — match/find/replace/split with bounded backtracking (3.2.0)</div>
<div><code>zip</code> — deflate write, CRC-verified read, traversal names rejected (3.2.0)</div>
<div><code>csv</code> — quoted fields, embedded newlines, CRLF (3.2.0)</div>
<div><code>audio</code> / <code>notify</code> — tones, WAV, notifications; honest false where unavailable (3.2.0)</div>
<div><code>game</code> — clamp, lerp, distance, rectangle/circle hit tests (3.2.0)</div>
<div><code>ffi</code> — UNSAFE native .dll/.so calls with typed variants (3.2.0)</div>
<div><code>socket</code> — raw TCP/UDP with timeouts, binary-safe (3.3.0)</div>
<div><code>stream</code> — buffered file streams, line by line (3.3.0)</div>
<div><code>big</code> / <code>dec</code> — exact big integers and decimals as strings (3.3.0)</div>
<div><code>gc.pin</code> — pin a heap value for FFI pointers (3.3.0)</div>
<div><code>born fmt</code> / <code>born check</code> — formatter and JSON diagnostics</div>
<div><code>born add</code> / <code>born search</code> / <code>born install</code> — registry, git, and path packages with lockfile hashes; direct <code>import "https://github.com/user/repo"</code> in code (3.3.0)</div>
<div><code>born lsp</code> — language server for editors (diagnostics, completion, hover, definition)</div>
<div><code>born debug</code> — interactive debugger (breakpoints, step/next/finish, print, backtrace)</div>
</div>
<p class="sub" style="margin:28px 0 0">See it in use:
<a href="examples.html">examples, a sample API client, a GUI counter app, concurrent HTTP and HTTPS API servers and two packages with an app</a>, or
start with the short <a href="tutorial.html">Born Guide</a>.</p>
<div class="note"><strong>Where Born stands:</strong> CI runs on
GitHub Actions (Linux and Windows) on every push and is green.
Windows output is verified under Wine and in CI; a run on a physical
Windows PC is still to do. Releases are on
<a href="{GITHUB}/releases">GitHub Releases</a>.
Android builds signed ARM64 APKs with a minimal Java host
shell; Born Notes was tested on a real OPPO A18 — UI working,
keyboard working, no crash. Memory
is garbage-collected with a 1 GiB heap cap (128 MiB on Android),
and strings are bytes.
The full list is in
<a href="limitations.html">Limitations</a>.</div>
</div></section>"""
    return page("Born — readable code, native speed",
                "Born is a self-hosted programming language that compiles "
                "directly to native code for Windows, Linux, and Android (ARM64 APK), or to WebAssembly for the browser.",
                body, "index.html")

def doc_page(md_file, title, desc, active, search=False, extra=""):
    with open(os.path.join(ROOT, md_file), encoding="utf-8") as f:
        body_html, toc = render_md(f.read())
    toc_html = "".join(
        f'<a class="{"l3" if lvl == 3 else ""}" href="#{sl}">{html.escape(t)}</a>'
        for lvl, t, sl in toc)
    search_html = ('<input class="search" id="docsearch" type="search" '
                   'placeholder="Search this page (try: net, map, try, fs.read)">'
                   if search else "")
    body = (f'<div class="wrap doc"><aside class="toc"><b>On this page</b>'
            f'{toc_html}</aside><article>{search_html}{body_html}{extra}'
            f"</article></div>")
    return page(title, desc, body, active)

EXAMPLES = [
 ("hello.born", "Hello: start/end, variables, output"),
 ("main.born", "The complete first example: fib, loops, interpolation"),
 ("fib.born", "Recursion and functions"),
 ("input.born", "Reading input with ask"),
 ("lists-records.born", "Lists and type records"),
 ("strings.born", "String tools (import str)"),
 ("errors.born", "try / else / fail error handling"),
 ("files.born", "Reading and writing files (import fs)"),
 ("json.born", "JSON text (import json)"),
 ("math-time.born", "Math and time"),
 ("net.born", "HTTP requests (import net)"),
 ("https.born", "HTTPS with certificate verification"),
 ("selfhost-ready.born", "Maps, args, bits and byte IO — the compiler toolkit"),
 ("libs.born", "Library pack: crypto, db, regex, zip, csv, game (3.2.0)"),
 ("ffi.born", "UNSAFE native library calls with ffi (3.2.0)"),
 ("socket.born", "Raw TCP and UDP sockets (3.3.0)"),
 ("stream.born", "Buffered file streams, 1000 lines (3.3.0)"),
 ("gc-pin.born", "Pin a string for C with gc.pin (3.3.0)"),
 ("big-dec.born", "Exact big/dec math, statistics, formatting, graphemes (3.3.0)"),
]

def examples_page():
    parts = ['<section><div class="wrap"><h2>Examples</h2>'
             '<p class="sub">Real programs from the repository. Build any of '
             'them with <code>born build name.born</code>, then run it.</p>']
    for fname, desc in EXAMPLES:
        path = os.path.join(ROOT, "examples", fname)
        if not os.path.exists(path):
            continue
        with open(path, encoding="utf-8") as f:
            code = f.read()
        parts.append(f"<h3>{fname}</h3><p class='sub'>{desc}</p>"
                     + codebox(code, fname))
    api = os.path.join(ROOT, "examples", "apps", "api-client", "main.born")
    if os.path.exists(api):
        with open(api, encoding="utf-8") as f:
            code = f.read()
        parts.append("<h3>Sample app: API client</h3><p class='sub'>A real "
                     "console app in Born: weather, currency conversion and "
                     "generic JSON fetch over HTTPS, no API key needed. "
                     f'<a href="{GITHUB}/tree/main/examples/apps/api-client">'
                     "Source and README on GitHub</a>.</p>"
                     + codebox(code, "examples/apps/api-client/main.born"))
    gui = os.path.join(ROOT, "examples", "apps", "gui-counter", "main.born")
    if os.path.exists(gui):
        with open(gui, encoding="utf-8") as f:
            code = f.read()
        parts.append("<h3>Sample app: GUI counter</h3><p class='sub'>A dark "
                     "desktop window in Born: buttons, text input, checkbox "
                     "and list, driven by the gui poll-event loop. Native "
                     "Win32 on Windows, X11 on Linux, software-rendered "
                     "on Android. "
                     f'<a href="{GITHUB}/tree/main/examples/apps/gui-counter">'
                     "Source, README and screenshots on GitHub</a>.</p>"
                     + codebox(code, "examples/apps/gui-counter/main.born"))
    paint = os.path.join(ROOT, "examples", "apps", "gui-paint", "main.born")
    if os.path.exists(paint):
        with open(paint, encoding="utf-8") as f:
            code = f.read()
        parts.append("<h3>Sample app: GUI paint + bounce game</h3><p class='sub'>"
                     "Layout containers, a PNG image, menus, a 16 ms timer "
                     "and a pixel canvas in one poll loop: drag to paint, "
                     "or play the bouncing-ball game with mouse and arrow "
                     "keys. "
                     f'<a href="{GITHUB}/tree/main/examples/apps/gui-paint">'
                     "Source, README and screenshots on GitHub</a>.</p>"
                     + codebox(code, "examples/apps/gui-paint/main.born"))
    for app, title, desc in (
        ("api-server", "Sample app: HTTP API server",
         "A concurrent JSON API over plain HTTP: one thread per "
         "client, a mutex-guarded counter, keep-alive. Dual-stack "
         "IPv6+IPv4."),
        ("https-server", "Sample app: HTTPS API server",
         "The same JSON API over TLS with "
         "<code>server.listenTls(port, certFile, keyFile)</code> — "
         "OpenSSL on Linux, SChannel on Windows, TLS 1.2+. The "
         "README shows how to make a self-signed certificate for "
         "local testing."),
    ):
        path = os.path.join(ROOT, "examples", "apps", app, "main.born")
        if os.path.exists(path):
            with open(path, encoding="utf-8") as f:
                code = f.read()
            parts.append(f"<h3>{title}</h3><p class='sub'>{desc} "
                         f'<a href="{GITHUB}/tree/main/examples/apps/{app}">'
                         "Source and README on GitHub</a>.</p>"
                         + codebox(code, f"examples/apps/{app}/main.born"))
    parts.append("</div></section>")
    return page("Examples — Born", "Runnable Born example programs.",
                "".join(parts), "examples.html")

def download_page():
    body = f"""
<section><div class="wrap"><h2>Get Born</h2>
<p class="sub">Born {VERSION} for Windows and Linux on x86-64,
Android on ARM64 (signed APKs, since 3.1.0), plus a
WebAssembly target you can try right now in the
<a href="playground.html">playground</a>.
Download a release zip from
<a href="{GITHUB}/releases">GitHub Releases</a> and unzip it, or
build the compiler from source. It is one command, and the result
is one binary with no other installs needed to write Born
programs. Then follow the short <a href="tutorial.html">Born
Guide</a>: install, hello, a window app, an Android APK.</p>
<div class="note"><strong>Honest status:</strong> Windows builds are
verified under Wine; a run on a physical Windows PC is still to do.
Born Notes was tested on a real OPPO A18: UI working, keyboard
working, no crash. Building an APK needs no Android SDK, Gradle, or Kotlin (the APK
contains a minimal Java host shell, host glue only, with all app
code in Born), and HTTPS on Android fails cleanly for now while
plain HTTP works. On Linux, programs that use the <code>net</code>
module or <code>server.listenTls</code> also use the system OpenSSL
(<code>libssl.so.3</code>, present on most systems); plain HTTP
server programs do not link it.</div>
<h3>1. Get the source</h3>
{codebox(f"git clone {GITHUB}.git\ncd born-language", "Shell", "text")}
<h3>2. Build the compiler</h3>
<p class="sub">Needs a C++17 compiler. This builds the bootstrap compiler;
the Born compiler itself is in <code>src-born/</code> and can then
build itself (see the self-hosting proof on the home page).</p>
{codebox("g++ -O2 -std=c++17 src/born.cpp -o born        # Linux\n./build.sh                                      # same thing", "Linux", "text")}
{codebox("g++ -O2 -std=c++17 src\\born.cpp -o born.exe    # Windows, MinGW\ncl /O2 /std:c++17 src\\born.cpp /Fe:born.exe    # Windows, MSVC\nbuild.bat                                       # same thing", "Windows", "text")}
<h3>3. Write and run your first program</h3>
{codebox(HELLO, "hello.born")}
{codebox("born build hello.born\n./hello          # Linux\nhello.exe        # Windows", "Shell", "text")}
<h3>Compiler commands</h3>
{codebox("born build main.born                 compile main.born\nborn build main.born -o app          name the output executable\nborn build main.born --target windows\nborn build main.born --target linux\nborn build main.born --target wasm     WebAssembly module (playground)\nborn build main.born --target android  signed Android APK (ARM64)\nborn build main.born --target android-console\n                                       ARM64 ELF for an Android shell\nborn check main.born                 check only, no executable\nborn fmt main.born                   format in the canonical style\nborn check --json main.born          machine-readable diagnostics\nborn init [name]                     create born.toml and main.born\nborn add <name>[@version]            add a registry package and install it\nborn add <git-url>[@ref]             add a git dependency and install it\nborn add --path <dir>                add a local path dependency\nborn search [text]                   list registry packages matching text\nborn install [--offline]             resolve dependencies, write born.lock\nborn build                           build the manifest package\nborn build main.born --debug         debug build + main.bdbg debug info\nborn debug main.born                 interactive debugger\nborn lsp                             language server on stdio (LSP)\nborn --version", "CLI", "text")}
<p class="sub">Next: the short <a href="tutorial.html">Born Guide</a>
teaches the basics step by step, and the <a href="docs.html">spec</a>
is the complete reference. Source, issues and releases live on
<a href="{GITHUB}">GitHub</a>.</p>
</div></section>"""
    return page("Download — Born", "Build the Born compiler from source "
                "for Windows or Linux; build Android APKs and WebAssembly modules.", body, "download.html")

FAQ = """
<h2 id="faq">FAQ</h2>
<h3>Is Born production-ready?</h3>
<p>For your own tools and small apps, yes: self-hosted, 283/284 native tests
(the UDP loopback case is skipped in the build sandbox; plus
139/139 applicable cases on the WebAssembly target),
fuzz-tested, HTTPS client and server with verification, IPv6,
Unicode strings, explicit errors, and a garbage
collector that bounds long-running allocating programs. For large
systems, read the limits above first: a 1 GiB heap cap (128 MiB
on Android) with
stop-the-world pauses, byte strings with code-point and
grapheme-cluster Unicode tools, no
physical-Windows-PC verification yet. Android is device-tested
on an OPPO A18; other Android devices are not yet tested.</p>
<h3>Does Born handle Unicode?</h3>
<p>Yes, since 2.11.0. Strings are byte strings (<code>len</code> counts
bytes, UTF-8 passes through files, HTTP and JSON unchanged), and the
<code>str.char*</code> tools count Unicode code points:
<code>str.charLen</code>, <code>str.charAt</code>,
<code>str.charSlice</code>, <code>str.reverse</code>,
<code>str.validUtf8</code> and friends. Invalid UTF-8 is a catchable
error naming the byte offset, never silently replaced.
<code>str.upper</code>/<code>str.lower</code> handle ASCII and Latin-1
letters. Since 3.3.0 <code>str.graphemes</code> /
<code>str.graphemeLen</code> / <code>str.graphemeSlice</code>
count user-perceived characters (flags, ZWJ emoji, combining
marks stay together; a practical UAX #29 subset). There is no
locale handling yet. Try the Unicode preset in the
<a href="playground.html">playground</a>.</p>
<h3>Where do I download Born?</h3>
<p>Release zips are on
<a href="https://github.com/nardjay/born-language/releases">GitHub
Releases</a>. Unzip, run <code>born --version</code>, then follow
the <a href="tutorial.html">Born Guide</a>. Building from source
is also one command; see <a href="download.html">Download</a>.</p>
<h3>Does Born need C or C++ to run my programs?</h3>
<p>No. The compiler and runtime are written in Born, and shipped
programs contain no C-compiled code. A C++ compiler is only needed to
build the bootstrap compiler the first time. The one exception to
"all Born" is the Android APK host: a minimal Java Activity shell
(13,624 bytes of dex) hosts the Born ARM64 library over JNI, as
host glue only — the same role JavaScript plays in the playground.
Your app code, the runtime, and the GUI rendering are Born, and
building an APK needs no Java toolchain.</p>
<h3>macOS, Android, ARM?</h3>
<p>Android on ARM64 is supported since 3.1.0:
<code>born build main.born --target android</code> writes a signed
APK (minimal Java host shell, all app code in Born, no Android SDK
or Gradle needed to build), and <code>--target android-console</code>
writes an ARM64 ELF. The soft keyboard is implemented through the
shell; HTTPS on Android still fails cleanly (no app-accessible
<code>libssl</code>) while plain HTTP works. Born Notes was tested
on a real OPPO A18: UI and keyboard working, no crash. macOS is not
supported, by decision for now. Born also targets Windows and Linux
on x86-64 natively, plus WebAssembly for the browser console core.</p>
<h3>Can I run Born in the browser?</h3>
<p>Yes, since 2.7.0: the <a href="playground.html">playground</a> runs the
real Born compiler compiled to WebAssembly on your device — no server,
nothing uploaded. It is the console core: <code>net</code>,
<code>gui</code>, <code>thread</code> and <code>server</code> are not
supported on the wasm target (nor are <code>audio</code>,
<code>notify</code>, <code>ffi</code>, or <code>socket</code>;
<code>crypto</code>, <code>db</code>, <code>regex</code>,
<code>zip</code>, <code>csv</code>, <code>game</code>,
<code>stream</code>, <code>big</code>, and <code>dec</code> do
run there), and
<code>fs</code> is an in-memory file
system that starts empty on every run.</p>
<h3>Is there a GUI?</h3>
<p>Yes, since 2.5.0: <code>import gui</code> opens one dark window
with label, button, input, checkbox and list widgets and a poll-event
loop — native Win32 on Windows, X11 on Linux, and software-rendered
on Android since 3.1.0 (touch as the mouse, hardware keys and the
soft keyboard forwarded by the Java host shell, ASCII bitmap font).
Since 2.13.0 it also
has row/col layout containers, BMP/PNG images decoded in Born, a
menu bar, timers for animation, and a pixel canvas with key/mouse
events for 2D games. No dialogs or multiple windows yet.</p>
<h3>Is there editor support?</h3>
<p>Yes, since 2.9.0: <code>born lsp</code> is a Language Server
Protocol server (diagnostics, completion, hover,
go-to-definition, symbols, formatting), and
<code>editors/vscode/</code> in the repo/zip has a VS Code
extension with highlighting, snippets and a zero-dependency
client. It is not on the Marketplace yet; copy the folder into
your VS Code extensions folder.</p>
<h3>Is there a debugger?</h3>
<p>Yes, since 2.12.0: <code>born debug main.born</code> stops at the
first statement, then breakpoints (including conditional and
function breakpoints), <code>step</code>/<code>next</code>/<code>finish</code>,
<code>print</code>, <code>locals</code>, <code>backtrace</code> and
<code>list</code> work like a classic prompt debugger. Uncaught
errors stop in the debugger with variables inspectable.
<code>born build --debug</code> also writes <code>.bdbg</code> JSON
debug info. It is native-only (not wasm), variables are snapshots
(no assignment from the prompt yet), and the full rules are in the
spec, section 13.4.</p>
<h3>Can Born call native libraries?</h3>
<p>Yes, since 3.2.0, with <code>import ffi</code> — and it is
<strong>unsafe</strong>. <code>ffi.load</code> loads a
<code>.dll</code>/<code>.so</code>, and
<code>callInt</code>/<code>callVoid</code>/<code>callStr</code>/
<code>callFloat</code> call C functions by name (max 8
arguments, no variadic/struct-by-value/callbacks). A wrong
signature can crash your program, so only load libraries you
trust. It is a compile error on WebAssembly. Since 3.3.0
<code>gc.pin(value)</code> gives C a stable address for a Born
string/list/map/record that survives garbage collection;
<code>gc.unpin(addr)</code> releases it.</p>
<h3>Is there a package manager?</h3>
<p>Yes, since 2.8.0: dependencies are git URLs or local paths in a
<code>born.toml</code>, imported as namespaces
(<code>import "mathx"</code>), pinned by commit and SHA-256 hash in
<code>born.lock</code>. Since 2.14.0 they can also be added by
name from a JSON registry index (<code>born search math</code>,
<code>born add mathx</code>); the index is one file in the Born
repository, anyone can host their own, and publishing is a pull
request. Installing never runs package code. Since 3.3.0 you
can also import a repo directly in code:
<code>import "https://github.com/user/repo@v1.0.0"</code> —
the first build fetches it into the cache and pins it in
<code>born.lock</code>, later builds verify and work offline.</p>
<h3>Raw sockets, large files, exact money?</h3>
<p>Since 3.3.0: <code>import socket</code> is raw TCP/UDP with
timeouts and binary-safe data (no TLS — <code>net</code>/
<code>server</code> do HTTPS; compile error on WebAssembly).
<code>import stream</code> reads and writes files through
64 KiB buffers, a line at a time, on every target.
<code>import big</code> and <code>import dec</code> do exact
big-integer and decimal arithmetic on strings, so
<code>dec.add("0.1", "0.2")</code> is <code>"0.3"</code>.
Every function is in the
<a href="stdlib.html">standard library reference</a>.</p>
"""

# ------------------------------------------------------------- playground
# The playground runs the real Born compiler, compiled to WebAssembly
# (website/born.wasm, copied to dist/). The JavaScript below is host
# glue only -- the same `env` import surface as tools/wasm-host.mjs
# (stdout/stdin, clock, math, in-memory virtual FS, args/env). It is
# not a Born implementation: born.wasm compiles the source to a new
# .wasm module, and that module is what runs. The glue is written to
# dist/playground.js and also loads under Node (module.exports) so the
# exact browser code path can be tested headlessly.

PLAYGROUND_EXAMPLES = [
 {"name": "Hello", "stdin": "", "code": """start
  var name = "Xay"
  var total = 0
  out "hello {name}"
  for i in 1..=10
    total += i
  end
  out "1 + 2 + ... + 10 = {total}"
end
"""},
 {"name": "Fibonacci", "stdin": "", "code": """fun fib(n int) int
  if n < 2
    ret n
  end
  ret fib(n - 1) + fib(n - 2)
end

start
  for i in 0..=10
    out "fib({i}) = {fib(i)}"
  end
end
"""},
 {"name": "Lists, maps and records", "stdin": "", "code": """type Player
  name str
  hp int
end

start
  var party = [Player { name: "Xay", hp: 100 },
               Player { name: "Kathlea", hp: 90 }]
  var items = ["sword", "shield"]
  push(items, "potion")

  var scores map str int = map()
  scores["Xay"] = 100
  scores["Kathlea"] = 90

  for i in 0..len(party)
    out "{party[i].name} has {party[i].hp} hp"
  end
  for name in scores
    out "score {name}: {scores[name]}"
  end
  out "{len(items)} items: {items[0]}, {items[1]}, {items[2]}"
end
"""},
 {"name": "Try / errors", "stdin": "", "code": """import fs

fun loadName(path str) str
  try
    ret fs.read(path)
  else err
    fail "cannot load name: {err}"
  end
end

start
  var text = "fallback"
  try
    text = fs.read("missing.txt")
  else err
    out "caught: {err}"
  end
  out text

  try
    out loadName("missing.txt")
  else err
    out "caught: {err}"
  end
end
"""},
 {"name": "Strings and JSON", "stdin": "", "code": r"""import str
import json

start
  var parts = str.split("sword,shield,potion", ",")
  for part in parts
    out str.upper(part)
  end
  out str.join(parts, " + ")

  var doc = "\{\"name\": \"Xay\", \"age\": 20, \"score\": 9.5\}"
  out "valid: {json.valid(doc)}"
  out "name: {json.get(doc, "name")}"
  out "age: {json.getInt(doc, "age")}"
  out "score: {json.getFloat(doc, "score")}"
end
"""},
 {"name": "Unicode strings", "stdin": "", "code": """import str

start
  var text = "Hello 😀 ñ"
  out "bytes: {len(text)}"
  out "characters: {str.charLen(text)}"
  out "character 6: {str.charAt(text, 6)}"
  out "first word: {str.charSlice(text, 0, 5)}"
  out "graphemes: {str.graphemeLen("a👨‍👩‍👧b")}"
  out "reversed: {str.reverse(text)}"
  out "upper: {str.upper("café ñandú")}"
  out "valid UTF-8: {str.validUtf8(text)}"
end
"""},
 {"name": "Exact numbers (3.3.0)", "stdin": "", "code": """import big
import dec
import math
import str
import stream

start
  out big.pow("2", 100)
  out dec.add("0.1", "0.2")
  out dec.mul("19.99", "3")
  out math.fixed(2.675, 2)
  out math.grouped(1234567)
  out math.mean([1.0, 2.0, 3.0, 4.0])
  out str.padLeft("42", 5, "0")
  var w = stream.openWrite("notes.txt")
  stream.writeLine(w, "buffered")
  stream.close(w)
  var r = stream.openRead("notes.txt")
  out stream.readLine(r)
  stream.close(r)
end
"""},
 {"name": "Ask (input)", "stdin": "Xay\n20\n", "code": """start
  var name = ask "what is your name? "
  var age = int(ask "how old are you? ")

  out "hello {name}"
  out "next year you are {age + 1}"
end
"""},
]

PLAYGROUND_JS = r"""/* Born playground host glue.
   This is NOT a Born implementation. It only provides the `env`
   imports a Born WebAssembly module expects (the same surface as
   tools/wasm-host.mjs): stdout/stdin, clock, math, an in-memory
   virtual file system, args and env. The Born compiler itself --
   born.wasm, the real compiler compiled to WebAssembly -- compiles
   the source in the browser, and the module it produces is run. */
"use strict";

class BornExit extends Error {
  constructor(code) { super("born exit " + code); this.code = code; }
}

function makeHost(opts) {
  opts = opts || {};
  const state = {
    stdout: "", stderr: "", exitCode: null,
    files: opts.files || new Map(),
    handles: new Map(), nextHandle: 3,
    stdin: new TextEncoder().encode(opts.stdin || ""), stdinPos: 0,
    memory: null,
  };
  // os.args() on wasm is exactly this list (no program name).
  const args = (opts.args || []).slice();
  const envMap = opts.env || {};
  const cwd = opts.cwd || "/";
  const dec = new TextDecoder();
  const enc = new TextEncoder();
  function mem() { return new Uint8Array(state.memory.buffer); }
  function readStr(ptr, len) { return dec.decode(mem().subarray(ptr, ptr + len)); }
  function writeBytes(ptr, bytes, cap) {
    const n = Math.min(bytes.length, cap);
    mem().set(bytes.subarray(0, n), ptr);
    return n;
  }
  function vfsRead(p) {
    const b = state.files.has(p) ? state.files.get(p)
      : state.files.get(p.replace(/^\.\//, ""));
    return b === undefined ? null : b;
  }
  function vfsWrite(p, bytes, append) {
    if (append && state.files.has(p)) {
      const old = state.files.get(p);
      const merged = new Uint8Array(old.length + bytes.length);
      merged.set(old); merged.set(bytes, old.length);
      state.files.set(p, merged);
    } else state.files.set(p, bytes.slice());
    return true;
  }
  const imports = { env: {
    write(fd, ptr, len) {
      const text = readStr(ptr, len);
      if (fd === 2) state.stderr += text; else state.stdout += text;
      return len;
    },
    read_stdin(ptr, cap) {
      const n = Math.min(cap, state.stdin.length - state.stdinPos);
      if (n <= 0) return 0;
      mem().set(state.stdin.subarray(state.stdinPos, state.stdinPos + n), ptr);
      state.stdinPos += n;
      return n;
    },
    exit(code) { state.exitCode = code; throw new BornExit(code); },
    now_ms() { return BigInt(Date.now()); },
    sleep_ms(ms) {
      // Busy-wait host sleep, capped so a program cannot freeze the tab.
      const wait = Math.min(Math.max(Number(ms) || 0, 0), 5000);
      const end = Date.now() + wait;
      while (Date.now() < end) { /* host sleep */ }
    },
    sin: Math.sin, cos: Math.cos, pow: Math.pow,
    fs_open_read(ptr, len) {
      const data = vfsRead(readStr(ptr, len));
      if (data === null) return -1;
      const h = state.nextHandle++;
      state.handles.set(h, { data: new Uint8Array(data), pos: 0, write: null });
      return h;
    },
    fs_read(h, ptr, cap) {
      const e = state.handles.get(h);
      if (!e || !e.data) return -1;
      const n = Math.min(cap, e.data.length - e.pos);
      if (n <= 0) return 0;
      mem().set(e.data.subarray(e.pos, e.pos + n), ptr);
      e.pos += n;
      return n;
    },
    fs_open_write(ptr, len, append) {
      const p = readStr(ptr, len);
      const h = state.nextHandle++;
      state.handles.set(h, { data: null, pos: 0,
        write: { path: p, chunks: [], append: !!append } });
      return h;
    },
    fs_write(h, ptr, len) {
      const e = state.handles.get(h);
      if (!e || !e.write) return 0;
      e.write.chunks.push(mem().slice(ptr, ptr + len));
      return 1;
    },
    fs_close(h) {
      const e = state.handles.get(h);
      if (e && e.write) {
        let total = 0;
        for (const c of e.write.chunks) total += c.length;
        const all = new Uint8Array(total);
        let off = 0;
        for (const c of e.write.chunks) { all.set(c, off); off += c.length; }
        vfsWrite(e.write.path, all, e.write.append);
      }
      state.handles.delete(h);
    },
    fs_exists(ptr, len) { return state.files.has(readStr(ptr, len)) ? 1 : 0; },
    fs_remove(ptr, len) { return state.files.delete(readStr(ptr, len)) ? 1 : 0; },
    fs_size(ptr, len) {
      const data = vfsRead(readStr(ptr, len));
      return data === null ? -1n : BigInt(data.length);
    },
    fs_is_dir(ptr, len) {
      const p = readStr(ptr, len);
      if (p === "." || p === "/" || p === "") return 1;
      if (state.files.has(p.replace(/\/?$/, "/"))) return 1;
      const prefix = p.replace(/\/?$/, "/");
      for (const k of state.files.keys()) if (k.startsWith(prefix)) return 1;
      return 0;
    },
    fs_mkdir(ptr, len) {
      const key = readStr(ptr, len).replace(/\/?$/, "/");
      if (state.files.has(key)) return 0;
      state.files.set(key, new Uint8Array(0));
      return 1;
    },
    fs_list(ptr, len, buf, cap) {
      const p = readStr(ptr, len);
      const prefix = p === "." || p === "" ? "" : p.replace(/\/?$/, "/");
      const seen = new Set();
      for (const k of state.files.keys()) {
        if (prefix && !k.startsWith(prefix)) continue;
        const rest = k.slice(prefix.length);
        if (rest) seen.add(rest.split("/")[0]);
      }
      return writeBytes(buf, enc.encode([...seen].sort().join("\n")), cap);
    },
    fs_chmod(ptr, len) { return state.files.has(readStr(ptr, len)) ? 1 : 0; },
    arg_count() { return args.length; },
    arg_len(i) { return i >= 0 && i < args.length ? enc.encode(args[i]).length : -1; },
    arg_copy(i, ptr, cap) {
      if (i < 0 || i >= args.length) return -1;
      return writeBytes(ptr, enc.encode(args[i]), cap);
    },
    env_len(ptr, len) {
      const name = readStr(ptr, len);
      return name in envMap ? enc.encode(envMap[name]).length : -1;
    },
    env_copy(ptr, len, buf, cap) {
      const name = readStr(ptr, len);
      if (!(name in envMap)) return -1;
      return writeBytes(buf, enc.encode(envMap[name]), cap);
    },
    cwd_copy(ptr, cap) { return writeBytes(ptr, enc.encode(cwd), cap); },
  } };
  return { imports, state };
}

async function instantiateBorn(moduleOrBytes, host) {
  const result = await WebAssembly.instantiate(moduleOrBytes, host.imports);
  const instance = result.instance || result; // Module in -> Instance out
  host.state.memory = instance.exports.memory;
  return instance;
}

function callMain(instance, host) {
  try {
    const r = instance.exports.main();
    return typeof r === "number" ? r
      : (host.state.exitCode === null ? 0 : host.state.exitCode);
  } catch (e) {
    if (e instanceof BornExit) return e.code;
    if (e instanceof RangeError) {
      host.state.stderr += "runtime error: stack overflow\n";
      return 1;
    }
    throw e;
  }
}

function nowMs() {
  return typeof performance !== "undefined" ? performance.now() : Date.now();
}

/* Compile Born source with the Born compiler (a WebAssembly.Module
   or bytes). A fresh compiler instance per compile keeps runs
   isolated; the virtual FS holds main.born in and main.wasm out. */
async function compileBorn(compiler, source) {
  const files = new Map([["main.born", new TextEncoder().encode(source)]]);
  const host = makeHost({
    args: ["build", "main.born", "--target", "wasm", "-o", "main.wasm"],
    files, stdin: "",
  });
  const t0 = nowMs();
  let code;
  try {
    code = callMain(await instantiateBorn(compiler, host), host);
  } catch (e) {
    return { ok: false, code: 1, wasm: null, compileMs: nowMs() - t0,
      stdout: host.state.stdout,
      stderr: host.state.stderr + "compiler error: " +
        (e && e.message ? e.message : String(e)) + "\n" };
  }
  const wasm = files.get("main.wasm") || null;
  let stderr = host.state.stderr;
  if (code === 0 && !wasm) stderr += "compiler produced no main.wasm\n";
  return { ok: code === 0 && !!wasm, code, wasm, compileMs: nowMs() - t0,
    stdout: host.state.stdout, stderr };
}

/* Run a compiled Born module with the given standard input. */
async function runBorn(wasm, stdin) {
  let input = stdin || "";
  if (input && !input.endsWith("\n")) input += "\n";
  const host = makeHost({ args: [], files: new Map(), stdin: input });
  const t0 = nowMs();
  let code;
  try {
    code = callMain(await instantiateBorn(wasm, host), host);
  } catch (e) {
    return { code: 1, runMs: nowMs() - t0, stdout: host.state.stdout,
      stderr: host.state.stderr + "runtime error: " +
        (e && e.message ? e.message : String(e)) + "\n" };
  }
  return { code, runMs: nowMs() - t0,
    stdout: host.state.stdout, stderr: host.state.stderr };
}

async function compileAndRun(compiler, source, stdin) {
  const compile = await compileBorn(compiler, source);
  if (!compile.ok) return { compile, run: null };
  return { compile, run: await runBorn(compile.wasm, stdin) };
}

/* ---------------------------------------------------------- page UI */

const PG_EXAMPLES = __EXAMPLES_JSON__;

function pgEncodeCode(code) {
  const bytes = new TextEncoder().encode(code);
  let bin = "";
  for (let i = 0; i < bytes.length; i += 0x8000)
    bin += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
  return btoa(bin).replace(/\+/g, "-").replace(/\//g, "_").replace(/=+$/, "");
}
function pgDecodeCode(text) {
  const b64 = text.replace(/-/g, "+").replace(/_/g, "/");
  const bin = atob(b64 + "=".repeat((4 - b64.length % 4) % 4));
  const bytes = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
  return new TextDecoder().decode(bytes);
}

if (typeof document !== "undefined") {
  const root = document.getElementById("pg");
  const editor = document.getElementById("pg-editor");
  const gutter = document.getElementById("pg-gutter");
  const stdinBox = document.getElementById("pg-stdin");
  const select = document.getElementById("pg-example");
  const runBtn = document.getElementById("pg-run");
  const shareBtn = document.getElementById("pg-share");
  const shareStatus = document.getElementById("pg-share-status");
  const output = document.getElementById("pg-output");
  const compilerSize = root && root.dataset.compilerSize
    ? root.dataset.compilerSize : "about 4.4 MB";

  function updateGutter() {
    const lines = editor.value.split("\n").length;
    let text = "";
    for (let i = 1; i <= lines; i++) text += i + "\n";
    gutter.textContent = text;
    gutter.scrollTop = editor.scrollTop;
  }
  editor.addEventListener("input", updateGutter);
  editor.addEventListener("scroll", () => { gutter.scrollTop = editor.scrollTop; });
  editor.addEventListener("keydown", (e) => {
    if (e.key === "Tab") {
      e.preventDefault();
      const s = editor.selectionStart, t = editor.selectionEnd;
      editor.setRangeText("  ", s, t, "end");
      updateGutter();
    } else if (e.key === "Enter" && (e.ctrlKey || e.metaKey)) {
      e.preventDefault();
      run();
    }
  });

  function setExample(i) {
    const ex = PG_EXAMPLES[i];
    if (!ex) return;
    editor.value = ex.code;
    stdinBox.value = ex.stdin || "";
    updateGutter();
  }
  select.addEventListener("change", () => {
    setExample(Number(select.value));
    history.replaceState(null, "", location.pathname + location.search);
    shareStatus.textContent = "";
  });

  const fromHash = /[#&]code=([A-Za-z0-9_-]+)/.exec(location.hash || "");
  if (fromHash) {
    try { editor.value = pgDecodeCode(fromHash[1]); updateGutter(); }
    catch (e) { setExample(0); }
  } else setExample(0);

  function render(status, sections) {
    output.textContent = "";
    const bar = document.createElement("p");
    bar.className = "pg-status";
    bar.textContent = status;
    output.appendChild(bar);
    for (const sec of sections) {
      const label = document.createElement("p");
      label.className = "pg-label";
      label.textContent = sec.label;
      const pre = document.createElement("pre");
      pre.className = "pg-pre" + (sec.err ? " err" : "") +
        (sec.text ? "" : " pg-empty");
      pre.textContent = sec.text || "(empty)";
      output.appendChild(label);
      output.appendChild(pre);
    }
  }
  render("Not run yet. The compiler downloads on the first Run.", [
    { label: "Output", text: "" },
  ]);

  let compilerModule = null;
  let compilerPromise = null;
  function loadCompiler() {
    if (compilerModule) return Promise.resolve(compilerModule);
    if (!compilerPromise) {
      compilerPromise = fetch("born.wasm").then((res) => {
        if (!res.ok) throw new Error("could not download born.wasm (HTTP " +
          res.status + ")");
        return res.arrayBuffer();
      }).then((bytes) => WebAssembly.compile(bytes))
        .then((mod) => { compilerModule = mod; return mod; })
        .catch((e) => { compilerPromise = null; throw e; });
    }
    return compilerPromise;
  }
  function nextFrame() {
    return new Promise((resolve) =>
      requestAnimationFrame(() => setTimeout(resolve, 0)));
  }

  async function run() {
    if (runBtn.disabled) return;
    runBtn.disabled = true;
    shareStatus.textContent = "";
    try {
      if (!compilerModule)
        render("Loading the Born compiler (born.wasm, " + compilerSize +
          ")...", [{ label: "Output", text: "" }]);
      const compiler = await loadCompiler();
      render("Compiling with the Born compiler...", [
        { label: "Output", text: "" }]);
      await nextFrame();
      const compile = await compileBorn(compiler, editor.value);
      const compileMs = Math.round(compile.compileMs);
      if (!compile.ok) {
        const sections = [];
        if (compile.stdout)
          sections.push({ label: "Compiler output", text: compile.stdout });
        sections.push({ label: "Compiler errors", text: compile.stderr, err: true });
        render("Compile failed in " + compileMs + " ms · exit code " +
          compile.code, sections);
        return;
      }
      render("Compiled in " + compileMs + " ms. Running...", [
        { label: "Output", text: "" }]);
      await nextFrame();
      const result = await runBorn(compile.wasm, stdinBox.value);
      const sections = [];
      if (compile.stdout)
        sections.push({ label: "Compiler output", text: compile.stdout });
      if (compile.stderr)
        sections.push({ label: "Compiler messages", text: compile.stderr, err: true });
      sections.push({ label: "Output", text: result.stdout });
      if (result.stderr)
        sections.push({ label: "Errors", text: result.stderr, err: true });
      render("Compiled in " + compileMs + " ms · ran in " +
        Math.round(result.runMs) + " ms · exit code " + result.code, sections);
    } catch (e) {
      render("Could not run the playground.", [
        { label: "Errors", err: true,
          text: (e && e.message ? e.message : String(e)) + "\n" }]);
    } finally {
      runBtn.disabled = false;
    }
  }
  runBtn.addEventListener("click", run);

  shareBtn.addEventListener("click", async () => {
    const url = location.origin + location.pathname + "#code=" +
      pgEncodeCode(editor.value);
    history.replaceState(null, "", url);
    try {
      await navigator.clipboard.writeText(url);
      shareStatus.textContent = "Share link copied.";
    } catch (e) {
      shareStatus.textContent = "Share link is in the address bar.";
    }
  });
}

if (typeof module !== "undefined" && module.exports) {
  module.exports = { BornExit, makeHost, compileBorn, runBorn,
    compileAndRun, PG_EXAMPLES, pgEncodeCode, pgDecodeCode };
}
"""

def playground_js():
    return PLAYGROUND_JS.replace(
        "__EXAMPLES_JSON__", json.dumps(PLAYGROUND_EXAMPLES))

def playground_page():
    wasm_path = os.path.join(SITE, "born.wasm")
    if os.path.exists(wasm_path):
        size = f"{os.path.getsize(wasm_path) / 1_000_000:.1f} MB"
    else:
        size = "about 4.4 MB"
    options = "".join(
        f'<option value="{i}">{html.escape(ex["name"])}</option>'
        for i, ex in enumerate(PLAYGROUND_EXAMPLES))
    first = html.escape(PLAYGROUND_EXAMPLES[0]["code"])
    body = f"""
<div class="wrap pg-head">
<p class="eyebrow">Playground · WebAssembly target</p>
<h1>Run Born in your browser.</h1>
<p><strong>The Born compiler itself, compiled to WebAssembly, compiles
your code in your browser.</strong> This is not a JavaScript
re-implementation: <code>born.wasm</code> ({size}) is the real Born
compiler built for the WebAssembly target, and the module it produces
from your source is what runs. It downloads only when you first press
Run, and your code is compiled and run on this device — nothing is
sent to a server.</p>
<p>Edit the code, press <strong>Run</strong> (or Ctrl+Enter), and read
the output. <strong>Share</strong> copies a link with your code encoded
in the URL.</p>
</div>
<div class="wrap pg" id="pg" data-compiler-size="{size}">
<div class="pg-toolbar">
<label for="pg-example">Example</label>
<select class="pg-select" id="pg-example">{options}</select>
<button class="btn primary" id="pg-run" type="button">Run</button>
<button class="btn" id="pg-share" type="button">Share</button>
<span id="pg-share-status" role="status"></span>
</div>
<div class="pg-grid">
<div class="pg-pane">
<div class="bar">main.born</div>
<div class="pg-editorwrap">
<div class="pg-gutter" id="pg-gutter" aria-hidden="true">1</div>
<textarea class="pg-editor" id="pg-editor" spellcheck="false"
 wrap="off" aria-label="Born source code">{first}</textarea>
</div>
<div class="pg-stdinwrap">
<label for="pg-stdin">Standard input (read by <code>ask</code>, one line per answer)</label>
<textarea class="pg-stdin" id="pg-stdin" rows="2" spellcheck="false"
 aria-label="Standard input"></textarea>
</div>
</div>
<div class="pg-pane">
<div class="bar">Output</div>
<div class="pg-out" id="pg-output" aria-live="polite"></div>
</div>
</div>
<div class="note pg-note"><strong>Limits in the browser:</strong> the
console core of the language runs here. The <code>net</code>,
<code>gui</code>, <code>thread</code> and <code>server</code> modules
are not supported on the WebAssembly target, <code>fs</code> reads and
writes an in-memory file system that starts empty on every run,
<code>ask</code> reads the standard-input box above, and a single
sleep is capped at 5 seconds so a program cannot freeze the tab. For
the full language, <a href="download.html">build Born for Windows,
Linux, or Android</a> and compile to a native executable or APK.</div>
<script src="playground.js"></script>
</div>"""
    return page("Playground — Born",
                "Run Born in your browser: the real Born compiler, "
                "compiled to WebAssembly, compiles your code on this device.",
                body, "playground.html")

def main():
    if os.path.isdir(DIST):
        shutil.rmtree(DIST)
    os.makedirs(DIST)
    pages = {
        "index.html": home(),
        "tutorial.html": doc_page("TUTORIAL.md", "Born Guide — start here",
            "Install Born, write hello, make a window app, build an Android APK. Short steps, copy-paste code.", "tutorial.html"),
        "docs.html": doc_page("SPEC.md", "Language spec — Born",
            "The complete Born language reference.", "docs.html", search=True),
        "stdlib.html": doc_page("docs/STDLIB.md",
            "Standard library reference — Born",
            "Every Born standard library function (276) with an example, "
            "generated from the compiler signature table.",
            "stdlib.html", search=True),
        "faq.html": doc_page("docs/FAQ.md", "FAQ — Born",
            "Common questions about Born: install, targets, packages, "
            "errors, and limits.", "faq.html", search=True),
        "examples.html": examples_page(),
        "playground.html": playground_page(),
        "download.html": download_page(),
        "limitations.html": doc_page("LIMITATIONS.md", "Limitations — Born",
            "Born's known limits, stated plainly.", "limitations.html",
            extra=FAQ),
        "changelog.html": doc_page("CHANGELOG.md", "Changelog — Born",
            "Born release history.", "changelog.html"),
        "stability.html": doc_page("STABILITY.md", "Stability — Born",
            "The Born 3.x stability promise: semantic versioning, "
            "breaking changes, deprecation, and the support window.",
            "stability.html"),
    }
    for name, content in pages.items():
        with open(os.path.join(DIST, name), "w", encoding="utf-8") as f:
            f.write(content)
    with open(os.path.join(DIST, "style.css"), "w") as f:
        f.write(CSS)
    with open(os.path.join(DIST, "site.js"), "w") as f:
        f.write(JS)
    with open(os.path.join(DIST, "playground.js"), "w", encoding="utf-8") as f:
        f.write(playground_js())
    # The real Born compiler, compiled to WebAssembly, for the
    # playground. Built outside this script; copied when present.
    wasm_src = os.path.join(SITE, "born.wasm")
    if os.path.exists(wasm_src):
        shutil.copyfile(wasm_src, os.path.join(DIST, "born.wasm"))
    else:
        print("warning: website/born.wasm not found; "
              "playground Run will fail until it is placed there")
    for asset in ("born-logo.svg", "born-icon.svg"):
        src = os.path.join(ROOT, "assets", asset)
        if os.path.exists(src):
            svg = open(src, encoding="utf-8").read()
            svg = svg.replace("#8ab4ff", "#e08a2e").replace("#1b1e2e", "#1a1917")
            with open(os.path.join(DIST, asset), "w", encoding="utf-8") as f:
                f.write(svg)
    total = sum(os.path.getsize(os.path.join(DIST, f)) for f in os.listdir(DIST))
    print(f"built {len(pages)} pages, {total} bytes -> {DIST}")
    for f in sorted(os.listdir(DIST)):
        print(" ", f, os.path.getsize(os.path.join(DIST, f)))

if __name__ == "__main__":
    main()
