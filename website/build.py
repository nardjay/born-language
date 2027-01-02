#!/usr/bin/env python3
"""Build the Born language website into website/dist/.

Static, no dependencies (Python stdlib only). Tutorial, spec,
limitations and changelog pages are rendered from the markdown docs
in the repo root, so the site stays in sync with the docs: edit the
.md file, re-run this script, redeploy.

    python3 website/build.py
"""
import html
import os
import re
import shutil

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SITE = os.path.join(ROOT, "website")
DIST = os.path.join(SITE, "dist")
GITHUB = "https://github.com/nardjay/born-language"
VERSION = "2.6.0"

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
       ("docs.html", "Docs"), ("examples.html", "Examples"),
       ("download.html", "Download"), ("limitations.html", "Limitations")]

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
<footer><div class="wrap"><span>Born {VERSION} — MIT license. Windows + Linux, x86-64.</span>
<nav><a href="tutorial.html">Tutorial</a><a href="docs.html">Docs</a>
<a href="examples.html">Examples</a><a href="download.html">Download</a>
<a href="limitations.html">Limitations</a><a href="changelog.html">Changelog</a>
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

BENCH = [  # verified 2.6.0, median of 11, AMD EPYC VM, size from stdin
 ("Recursive fib(32)", "1.91 ms", "16.12 ms", "0.12x"),
 ("Loop sum 50M", "16.20 ms", "32.37 ms", "0.50x"),
 ("List push/sum 2M", "32.46 ms", "64.65 ms", "0.50x"),
 ("Record access 1M", "114.90 ms", "114.99 ms", "1.00x"),
 ("String building", "64.73 ms", "265.56 ms", "0.24x"),
 ("Startup", "1.63 ms", "1.87 ms", "0.87x"),
]


def home():
    rows = "".join(
        f'<tr><td>{n}</td><td>{b}</td><td>{c}</td>'
        f'<td class="{"win" if float(r[:-1]) < 1 else ""}">{r}</td></tr>'
        for n, b, c, r in BENCH)
    body = f"""
<div class="hero"><div class="wrap">
<div class="hero-grid"><div>
<p class="eyebrow">Born {VERSION} · Windows + Linux · x86-64</p>
<h1>Readable code.<br>Native speed.</h1>
<p class="lead">Born compiles straight to x86-64 machine code — a Windows
<code>.exe</code> or a Linux executable. No interpreter, no VM, no
runtime to install. The compiler and the runtime are written in Born
itself.</p>
<div class="btns">
<a class="btn primary" href="download.html">Get started</a>
<a class="btn" href="tutorial.html">Read the tutorial</a>
<a class="btn" href="{GITHUB}">{icon('gh')}GitHub</a></div>
</div><div>{codebox(HELLO, "hello.born")}</div></div>
<div class="facts">
<div class="fact"><b>0.12x</b><span>fib(32) time vs C (gcc -O2)</span></div>
<div class="fact"><b>192 / 192</b><span>tests pass, both compilers</span></div>
<div class="fact"><b>20 ms</b><span>for the Born compiler to compile a small program</span></div>
<div class="fact"><b>~21 KB</b><span>size of a small program</span></div>
<div class="fact"><b>Zero C</b><span>in shipped compiler and programs</span></div>
</div></div></div>

<section><div class="wrap">
<h2>Get started</h2>
<p class="sub">There is no published release yet, so you build the
compiler from source. One command, one binary, nothing else to install
to write Born programs.</p>
<div class="split"><div>
{codebox(f"git clone {GITHUB}.git\ncd born-language\n./build.sh            # Linux\nbuild.bat             # Windows", "Build the compiler", "text")}
</div><div>
{codebox("born build hello.born\n./hello               # Linux\nhello.exe             # Windows", "Compile and run", "text")}
</div></div>
<p class="sub" style="margin:4px 0 0">Details, requirements and the
full command list are on the <a href="download.html">download page</a>.</p>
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
in this slice-quantized table and slightly ahead in dedicated
medians (about 48 ms vs C about 49 ms); string building got much
faster in 2.4.0 because the garbage collector reuses freed buffers.</p>
<table><tr><th>Workload</th><th>Born {VERSION}</th><th>C (gcc -O2)</th><th>Born / C</th></tr>
{rows}</table>
<p class="sub" style="margin:0">Compiling the entire Born compiler
with itself takes about 1.4 s. Dedicated fib
runs measured fib(34) at 0.70 ms vs 13.71 ms for C. A stress program
making 42M allocations with about 82 KB live holds its heap flat at
about 8.5 MiB; the old arena died out-of-memory on it.</p>
</div>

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
for.</p>
<div class="stdlib">
<div><code>fs</code> — read, write and append files, byte-exact IO</div>
<div><code>net</code> — HTTP and HTTPS, certificates verified, redirects</div>
<div><code>json</code> — parse and build JSON</div>
<div><code>str</code> — split, join, trim, replace, search</div>
<div><code>math</code> / <code>time</code> — numbers, clocks, sleep</div>
<div><code>os</code> — arguments, environment, exit codes</div>
<div><code>bit</code> — bitwise operations</div>
<div><code>gc</code> — garbage collector control and heap statistics</div>
<div><code>gui</code> — dark desktop window: label, button, input, checkbox, list</div>
<div><code>thread</code> — real OS threads: spawn/join, mutexes, channels</div>
<div><code>server</code> — HTTP/1.1 server, keep-alive, strict size limits</div>
<div><code>born fmt</code> / <code>born check</code> — formatter and JSON diagnostics</div>
</div>
<p class="sub" style="margin:28px 0 0">See it in use:
<a href="examples.html">examples, a sample API client, a GUI counter app and a concurrent API server</a>, or
start with the <a href="tutorial.html">tutorial</a>.</p>
<div class="note"><strong>Where Born stands:</strong> Windows output
is verified under Wine; a run on a physical Windows PC is still to
do. There is no GitHub Release or CI yet, memory is garbage-collected
with a 512 MiB heap cap, and strings are bytes. The full list is in
<a href="limitations.html">Limitations</a>.</div>
</div></section>"""
    return page("Born — readable code, native speed",
                "Born is a self-hosted programming language that compiles "
                "directly to native x86-64 code for Windows and Linux.",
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
                     "Win32 on Windows, X11 on Linux. "
                     f'<a href="{GITHUB}/tree/main/examples/apps/gui-counter">'
                     "Source, README and screenshots on GitHub</a>.</p>"
                     + codebox(code, "examples/apps/gui-counter/main.born"))
    parts.append("</div></section>")
    return page("Examples — Born", "Runnable Born example programs.",
                "".join(parts), "examples.html")

def download_page():
    body = f"""
<section><div class="wrap"><h2>Get Born</h2>
<p class="sub">Born {VERSION} for Windows and Linux, x86-64 only.
There is no published GitHub Release yet and no official binary
download, so for now you build the compiler from source. It is one
command, and the result is one binary with no other installs needed
to write Born programs.</p>
<div class="note"><strong>Honest status:</strong> Windows builds are
verified under Wine; a run on a physical Windows PC is still to do.
On Linux, programs that use the <code>net</code> module also use the
system OpenSSL (<code>libssl.so.3</code>, present on most systems).</div>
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
{codebox("born build main.born                 compile main.born\nborn build main.born -o app          name the output executable\nborn build main.born --target windows\nborn build main.born --target linux\nborn check main.born                 check only, no executable\nborn fmt main.born                   format in the canonical style\nborn check --json main.born          machine-readable diagnostics\nborn --version", "CLI", "text")}
<p class="sub">Next: the <a href="tutorial.html">tutorial</a> teaches the
whole language, and the <a href="docs.html">spec</a> is the complete
reference. Source, issues and releases live on
<a href="{GITHUB}">GitHub</a>.</p>
</div></section>"""
    return page("Download — Born", "Build the Born compiler from source "
                "for Windows or Linux.", body, "download.html")

FAQ = """
<h2 id="faq">FAQ</h2>
<h3>Is Born production-ready?</h3>
<p>For your own tools and small apps, yes: self-hosted, 179/179 tests,
fuzz-tested, HTTPS with verification, explicit errors, and a garbage
collector that bounds long-running allocating programs. For large
systems, read the limits above first: a 512 MiB heap cap with
stop-the-world pauses, byte strings, IPv4-only networking, and no
physical-Windows-PC verification yet.</p>
<h3>Why is there no download button?</h3>
<p>There is no published GitHub Release yet, so a download button would
be a dead end. Building from source is one command; see
<a href="download.html">Download</a>.</p>
<h3>Does Born need C or C++ to run my programs?</h3>
<p>No. The compiler and runtime are written in Born, and shipped
programs contain no C-compiled code. A C++ compiler is only needed to
build the bootstrap compiler the first time.</p>
<h3>macOS, Android, ARM?</h3>
<p>Not supported, by decision for now. Born targets Windows and Linux
on x86-64 only.</p>
<h3>Is there a GUI?</h3>
<p>Yes, since 2.5.0: <code>import gui</code> opens one dark window
with label, button, input, checkbox and list widgets and a poll-event
loop — native Win32 on Windows, X11 on Linux. It is a v1: no layout
engine, images or menus yet. There is no package manager.</p>
"""

def main():
    if os.path.isdir(DIST):
        shutil.rmtree(DIST)
    os.makedirs(DIST)
    pages = {
        "index.html": home(),
        "tutorial.html": doc_page("TUTORIAL.md", "Tutorial — Born",
            "Learn the whole Born language, end to end.", "tutorial.html"),
        "docs.html": doc_page("SPEC.md", "Language spec — Born",
            "The complete Born language reference.", "docs.html", search=True),
        "examples.html": examples_page(),
        "download.html": download_page(),
        "limitations.html": doc_page("LIMITATIONS.md", "Limitations — Born",
            "Born's known limits, stated plainly.", "limitations.html",
            extra=FAQ),
        "changelog.html": doc_page("CHANGELOG.md", "Changelog — Born",
            "Born release history.", "changelog.html"),
    }
    for name, content in pages.items():
        with open(os.path.join(DIST, name), "w", encoding="utf-8") as f:
            f.write(content)
    with open(os.path.join(DIST, "style.css"), "w") as f:
        f.write(CSS)
    with open(os.path.join(DIST, "site.js"), "w") as f:
        f.write(JS)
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
