/*
 * shell_pages.c - the default internal pages, as data.
 *
 * Moved out of the engine adapter: an internal page is shell content, not something
 * one backend happens to generate. A view fetches it with host->res(url) and decides
 * how to show it (or not to show it at all).
 *
 *   minishell://settings.html   static page, driven by the generic host route
 *   minishell://newtab.html     search box + embedded logo watermark
 *   minishell://downloads.html  still generated in mb_view.c until the job table
 *                               moves into the shell (S2b of the task doc)
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "shell_pages.h"
#include "shell_downloads.h"

/* the settings page html (moved out of mb_view.c) */
static const char kSettingsHtml[] =
"<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
"<meta name=\"color-scheme\" content=\"light dark\">"
"<title>Settings</title><style>"
":root{--bg:#fff;--fg:#202124;--muted:#5f6368;--line:#e8eaed;--card:#f8f9fa;--accent:#1a73e8}"
"@media (prefers-color-scheme:dark){:root{--bg:#202124;--fg:#e8eaed;--muted:#9aa0a6;"
"--line:#3c4043;--card:#292a2d;--accent:#8ab4f8}}"
"html[data-theme=light]{--bg:#fff;--fg:#202124;--muted:#5f6368;--line:#e8eaed;"
"--card:#f8f9fa;--accent:#1a73e8}"
"html[data-theme=dark]{--bg:#202124;--fg:#e8eaed;--muted:#9aa0a6;--line:#3c4043;"
"--card:#292a2d;--accent:#8ab4f8}"
"*{box-sizing:border-box}"
"body{font:16px/1.65 'Segoe UI',system-ui,sans-serif;margin:0;padding:30px 36px;"
"background:var(--bg);color:var(--fg)}"
"h1{font-size:24px;margin:0 0 4px}"
"p.sub{color:var(--muted);margin:0 0 22px}"
"section{border:1px solid var(--line);border-radius:10px;padding:14px 18px;"
"margin:0 0 16px;max-width:720px;background:var(--card)}"
"h2{font-size:14px;text-transform:uppercase;letter-spacing:.04em;color:var(--muted);"
"margin:0 0 10px;font-weight:600}"
".row{display:flex;align-items:center;justify-content:space-between;gap:16px;padding:8px 0}"
".row+.row{border-top:1px solid var(--line)}"
".about-v{max-width:460px;text-align:right}"
".about-v code{word-break:break-all}"
/* The build version is the only thing in About that can be clicked: it links
 * to the commit on GitHub, so it uses the accent colour (the inner <code>
 * would otherwise keep the body colour). */
".about-link,.about-link code{color:var(--accent);text-decoration:none}"
".about-link:hover code{text-decoration:underline}"
".about-when{color:var(--muted)}"
"label.opt{display:inline-flex;align-items:center;gap:6px;margin-right:18px;cursor:pointer}"
"select{font:inherit;padding:4px 8px;border-radius:6px;border:1px solid var(--line);"
"background:var(--bg);color:var(--fg)}"
/* Custom dropdown: the engine's native <select> popup needs two clicks (the
 * first only focuses) and opens at the wrong place, so the page draws its own
 * list right under the control. */
".dd{position:relative;min-width:158px}"
".dd-btn{width:100%;text-align:left;padding:6px 30px 6px 10px;border-radius:6px;"
"border:1px solid var(--line);background:var(--bg);color:var(--fg);cursor:pointer;"
"position:relative;font:inherit}"
".dd-btn::after{content:'';position:absolute;right:11px;top:50%;width:6px;height:6px;"
"border-right:2px solid currentColor;border-bottom:2px solid currentColor;"
"transform:translateY(-70%) rotate(45deg)}"
".dd-menu{position:absolute;left:0;top:calc(100% + 4px);min-width:100%;z-index:20;"
"display:none;padding:4px;border-radius:8px;border:1px solid var(--line);"
"background:var(--bg);box-shadow:0 8px 24px rgba(0,0,0,.18)}"
".dd.open .dd-menu{display:block}"
".dd-item{padding:5px 10px;border-radius:5px;cursor:pointer;white-space:nowrap}"
".dd-item:hover{background:var(--card)}"
".dd-item[aria-selected=true]{color:var(--accent);font-weight:600}"
"button{font:inherit;padding:6px 14px;border-radius:6px;border:1px solid var(--line);"
"background:var(--bg);color:var(--fg);cursor:pointer}"
"button:hover{border-color:var(--accent);color:var(--accent)}"
"input[type=text]{font:inherit;padding:6px 10px;border-radius:6px;border:1px solid var(--line);"
"background:var(--bg);color:var(--fg);min-width:280px}"
"textarea{font:14px Consolas,monospace;padding:8px 10px;border-radius:6px;border:1px solid var(--line);"
"background:var(--bg);color:var(--fg);min-width:320px;min-height:76px;resize:vertical}"
"code{font:14px Consolas,monospace;color:var(--muted);word-break:break-all}"
"</style></head><body>"
"<h1>Settings</h1><p class=\"sub\">Changes apply immediately and are saved to the profile.</p>"

"<section><h2>Appearance</h2><div class=\"row\"><div>"
"<label class=\"opt\"><input type=\"radio\" name=\"theme\" value=\"system\">System</label>"
"<label class=\"opt\"><input type=\"radio\" name=\"theme\" value=\"light\">Light</label>"
"<label class=\"opt\"><input type=\"radio\" name=\"theme\" value=\"dark\">Dark</label>"
"</div></div></section>"

"<section><h2>On startup</h2>"
"<div class=\"row\" style=\"display:block\">"
"<label class=\"opt\"><input type=\"radio\" name=\"startup\" value=\"0\">Open the New Tab page</label><br>"
"<label class=\"opt\"><input type=\"radio\" name=\"startup\" value=\"1\">Continue where you left off</label><br>"
"<label class=\"opt\"><input type=\"radio\" name=\"startup\" value=\"2\">Open a specific page or set of pages</label>"
"</div>"
"<div class=\"row\" id=\"startupPagesRow\" style=\"display:none;align-items:flex-start\">"
"<div>Pages<br><code>One URL per line</code></div>"
"<textarea id=\"startupPages\" spellcheck=\"false\" placeholder=\"https://www.baidu.com/\"></textarea>"
"</div></section>"

"<section><h2>Search</h2><div class=\"row\"><div>Engine used by the address bar</div>"
"<div class=\"dd\" id=\"searchDD\" data-value=\"baidu\">"
"<button type=\"button\" class=\"dd-btn\">Baidu</button>"
"<div class=\"dd-menu\">"
"<div class=\"dd-item\" data-value=\"baidu\">Baidu</div>"
"<div class=\"dd-item\" data-value=\"bing\">Bing</div>"
"<div class=\"dd-item\" data-value=\"google\">Google</div>"
"<div class=\"dd-item\" data-value=\"duckduckgo\">DuckDuckGo</div>"
"</div></div></div></section>"

"<section><h2>Pages</h2>"
"<div class=\"row\"><div>Page zoom (all tabs)</div>"
"<div class=\"dd\" id=\"zoomDD\" data-value=\"100\">"
"<button type=\"button\" class=\"dd-btn\">100</button>"
"<div class=\"dd-menu\">"
"<div class=\"dd-item\" data-value=\"50\">50</div>"
"<div class=\"dd-item\" data-value=\"67\">67</div>"
"<div class=\"dd-item\" data-value=\"75\">75</div>"
"<div class=\"dd-item\" data-value=\"80\">80</div>"
"<div class=\"dd-item\" data-value=\"90\">90</div>"
"<div class=\"dd-item\" data-value=\"100\">100</div>"
"<div class=\"dd-item\" data-value=\"110\">110</div>"
"<div class=\"dd-item\" data-value=\"125\">125</div>"
"<div class=\"dd-item\" data-value=\"150\">150</div>"
"<div class=\"dd-item\" data-value=\"175\">175</div>"
"<div class=\"dd-item\" data-value=\"200\">200</div>"
"</div></div></div></section>"

"<section><h2>Page engine</h2><div class=\"row\"><div>How pages are rendered<br>"
"<code>Applies after restart</code></div>"
"<div class=\"dd\" id=\"engineDD\" data-value=\"engine\">"
"<button type=\"button\" class=\"dd-btn\">Built-in engine</button>"
"<div class=\"dd-menu\">"
"<div class=\"dd-item\" data-value=\"engine\">Built-in engine</div>"
"<div class=\"dd-item\" data-value=\"null\">Null engine (no pages)</div>"
"</div></div></div></section>"

"<section><h2>Display</h2>"
"<div class=\"row\"><div>Animation speed</div>"
"<div style=\"display:flex;align-items:center;gap:8px;flex:none;white-space:nowrap\">"
"<input type=\"range\" id=\"animRange\" min=\"-100\" max=\"100\" step=\"1\" value=\"0\" "
"style=\"width:220px;flex:none;vertical-align:middle\">"
"<code id=\"animLabel\" style=\"display:inline-block;width:4.5em;text-align:right\">1x</code>"
"</div></div>"
"<div class=\"row\"><div>System scaling (from Windows)</div>"
"<div><span id=\"scale\"></span> <code id=\"dpi\"></code></div></div>"
"<div class=\"row\"><div>Page zoom</div>"
"<div><code>Default zoom above, or Ctrl + / - / 0 (on top of the system scaling)</code></div></div></section>"

"<section><h2>Data</h2>"
"<div class=\"row\"><div>History: <span id=\"history\">0</span> entries</div>"
"<button id=\"clearHistory\">Clear history</button></div>"
"<div class=\"row\"><div>Downloads folder<br><code id=\"downloads\"></code></div>"
"<button id=\"openDownloads\">Open</button></div>"
"<div class=\"row\"><div>Profile folder<br><code id=\"profile\"></code></div>"
"<button id=\"openProfile\">Open</button></div></section>"

"<section><h2>About</h2>"
"<div class=\"row\"><div>Shell</div><div class=\"about-v\"><a id=\"versionLink\" "
"class=\"about-link\" target=\"_blank\" title=\"Open this commit on GitHub\">"
"<code id=\"version\"></code></a><code id=\"versionBuilt\" class=\"about-when\"></code></div></div>"
"<div class=\"row\"><div>Project</div><div class=\"about-v\"><code id=\"project\"></code></div></div>"
"<div class=\"row\"><div>Engine</div><div class=\"about-v\"><code id=\"engine\"></code></div></div>"
"<div class=\"row\"><div>Engine SHA-256</div><div class=\"about-v\"><code id=\"enginehash\"></code></div></div>"
"<div class=\"row\"><div>Launched with</div><div class=\"about-v\"><code id=\"launch\"></code></div></div>"
"<div class=\"row\"><div>Environment</div><div class=\"about-v\"><code id=\"env\"></code></div></div>"
"</section>"

"<script>"
"var __hostId=0,__hostCb={};"
"function post(t){try{agavePostMessage(t)}catch(e){}}"
"function hostCall(verb,payload,cb){var id=++__hostId;if(cb)__hostCb[id]=cb;"
"post('host:'+verb+':'+id+':'+payload);}"
"function hostApply(json){try{var o=JSON.parse(json);for(var k in o)show(k,o[k]);}catch(e){}}"
"function hostEvent(name,payload){"
"if(name==='settings')hostApply(payload);"
"else if(name==='theme'){document.documentElement.setAttribute('data-theme',payload==='system'?'':payload);}}"
"function hostDispatch(m){"
"if(m.slice(0,5)!=='host:')return false;"
"if(m.slice(5,11)==='event:'){var e=m.slice(11),c=e.indexOf(':');"
"hostEvent(c<0?e:e.slice(0,c),c<0?'':e.slice(c+1));return true;}"
"var p=m.slice(5),c=p.indexOf(':');if(c<0)return true;"
"var id=+p.slice(0,c),r=p.slice(c+1),ok=r.charAt(0)==='1',payload=r.slice(2);"
"var cb=__hostCb[id];if(cb){delete __hostCb[id];cb(ok,payload);}return true;}"
"function set(k,v){hostCall('set','settings.'+k+'='+v,function(ok,json){hostApply(json)});}"
"function ddClose(){var all=document.querySelectorAll('.dd.open');"
"for(var i=0;i<all.length;i++)all[i].classList.remove('open');}"
"function ddSelect(id,v){"
"var dd=document.getElementById(id);if(!dd)return;"
"dd.setAttribute('data-value',v);"
"var items=dd.querySelectorAll('.dd-item'),label='';"
"for(var i=0;i<items.length;i++){"
"var on=items[i].getAttribute('data-value')===String(v);"
"items[i].setAttribute('aria-selected',on?'true':'false');"
"if(on)label=items[i].textContent;}"
"if(label)dd.querySelector('.dd-btn').textContent=label;}"
"function animPercent(pos){return Math.round(100*Math.pow(10,pos/100));}"
"function animPos(percent){var p=Math.round(100*Math.log(percent/100)/Math.LN10);"
"return p<-100?-100:(p>100?100:p);}"
"function animText(percent){return percent===100?'1x':"
"(percent<100?(percent/100).toFixed(2):(percent/100).toFixed(1))+'x';}"
"function ddWire(id,key){"
"var dd=document.getElementById(id);if(!dd)return;"
"var btn=dd.querySelector('.dd-btn'),menu=dd.querySelector('.dd-menu');"
"btn.addEventListener('click',function(e){"
"e.stopPropagation();var was=dd.classList.contains('open');ddClose();"
"if(!was)dd.classList.add('open');});"
"menu.addEventListener('click',function(e){"
"var it=e.target;"
"while(it&&it!==menu&&!it.classList.contains('dd-item'))it=it.parentNode;"
"if(!it||it===menu)return;"
"var v=it.getAttribute('data-value');"
"ddSelect(id,v);ddClose();set(key,v);});"
"}"
/* The Page engine dropdown only has static rows for the built-in and null
 * choices. A backend picked from the app menu (or saved in prefs) gets a row
 * added here, so the stored preference is not displayed as "Built-in engine";
 * the host sends its own label in shellenginelabel. */
"var __engVal='',__engLabel='';"
"function engineDDApply(){"
"var dd=document.getElementById('engineDD');if(!dd||!__engVal)return;"
"var menu=dd.querySelector('.dd-menu'),items=menu.querySelectorAll('.dd-item'),it=null;"
"for(var i=0;i<items.length;i++)"
"if(items[i].getAttribute('data-value')===String(__engVal))it=items[i];"
"if(!it){it=document.createElement('div');it.className='dd-item';"
"it.setAttribute('data-value',__engVal);menu.appendChild(it);}"
"if(__engLabel)it.textContent=__engLabel;"
"ddSelect('engineDD',__engVal);}"
"function show(k,v){"
"if(k==='theme'){var r=document.querySelector('input[name=theme][value='+v+']');"
"if(r)r.checked=true;document.documentElement.setAttribute('data-theme',v==='system'?'':v);}"
"else if(k==='search'){ddSelect('searchDD',v);}"
"else if(k==='zoom'){ddSelect('zoomDD',v);}"
"else if(k==='shellengine'){__engVal=v;engineDDApply();}"
"else if(k==='shellenginelabel'){__engLabel=v;engineDDApply();}"
"else if(k==='anim_speed'){var p=+v;var ar=document.getElementById('animRange');"
"if(ar){ar.value=animPos(p);document.getElementById('animLabel').textContent=animText(p);}}"
"else if(k==='startup'){"
"var sr=document.querySelectorAll('input[name=startup]');"
"for(var i=0;i<sr.length;i++)sr[i].checked=(sr[i].value===String(v));"
"document.getElementById('startupPagesRow').style.display=(''+v==='2')?'':'none';}"
"else if(k==='pages'){var ta=document.getElementById('startupPages');"
"if(ta)ta.value=(v&&v.join)?v.join('\\n'):'';}"
"else if(k==='page'){var ta=document.getElementById('startupPages');"
"ta.value=(ta.value?ta.value+'\\n':'')+v;}"
"else if(k==='history'){document.getElementById('history').textContent=v;}"
"else if(k==='downloads'){document.getElementById('downloads').textContent=v;}"
"else if(k==='profile'){document.getElementById('profile').textContent=v;}"
"else if(k==='scale'){document.getElementById('scale').textContent=v;}"
"else if(k==='dpi'){document.getElementById('dpi').textContent=v;}"
"else if(k==='version'){var vb=v.indexOf(', built ');"
"document.getElementById('version').textContent=vb>0?v.slice(0,vb):v;"
"document.getElementById('versionBuilt').textContent=vb>0?v.slice(vb):'';}"
"else if(k==='commiturl'){document.getElementById('versionLink').href=v;}"
"else if(k==='project'){document.getElementById('project').textContent=v;}"
"else if(k==='engine'){document.getElementById('engine').textContent=v;}"
"else if(k==='enginehash'){document.getElementById('enginehash').textContent=v;}"
"else if(k==='launch'){document.getElementById('launch').textContent=v;}"
"else if(k==='env'){document.getElementById('env').textContent=v;}"
"}"
"window.onAgaveMessage=function(m){hostDispatch(m);};"
/* The shell injects agavePostMessage on document ready, i.e. after this script
 * has run, so the first request has to wait for it instead of firing once and
 * giving up (an inline post at parse time silently does nothing). */
"function boot(){"
"if(typeof agavePostMessage!=='function'){setTimeout(boot,60);return;}"
"hostCall('get','settings',function(ok,json){hostApply(json)});}"
"function wire(){"
"ddWire('searchDD','search');"
"ddWire('zoomDD','zoom');"
"ddWire('engineDD','shellengine');"
"var ar=document.getElementById('animRange');"
"if(ar)ar.addEventListener('input',function(){var p=animPercent(+this.value);"
"document.getElementById('animLabel').textContent=animText(p);set('anim_speed',p);});"
"var sr=document.querySelectorAll('input[name=startup]');"
"for(var i=0;i<sr.length;i++)sr[i].addEventListener('change',function(){"
"set('startup',this.value);"
"document.getElementById('startupPagesRow').style.display=(this.value==='2')?'':'none';});"
"document.getElementById('startupPages').addEventListener('change',function(){"
"var lines=this.value.split(/\\r?\\n/);"
"set('pages','');"
"for(var i=0;i<lines.length;i++){var u=lines[i].replace(/^\\s+|\\s+$/g,'');"
"if(u)set('page',u);}});"
"document.addEventListener('click',ddClose);"
"document.addEventListener('keydown',function(e){if(e.key==='Escape')ddClose();});"
"var t=document.querySelectorAll('input[name=theme]');"
"for(var i=0;i<t.length;i++)t[i].addEventListener('change',function(){set('theme',this.value)});"
"document.getElementById('clearHistory').addEventListener('click',function(){"
"if(confirm('Clear the browsing history?'))hostCall('action','settings.clear-history|')});"
"document.getElementById('openDownloads').addEventListener('click',function(){"
"hostCall('action','settings.open-downloads|')});"
"document.getElementById('openProfile').addEventListener('click',function(){"
"hostCall('action','settings.open-profile|')});"
"}"
"if(document.readyState==='loading')"
"document.addEventListener('DOMContentLoaded',wire);"
"else wire();"
"boot();"
"</script></body></html>";

/* the new tab page: head/tail + the embedded watermark */
/* app.rc: the new tab watermark (assets/logo.svg). */
#define IDR_NEWTAB_LOGO 202

/* Reads a RCDATA resource from this executable. The result is a NUL-terminated
 * heap copy (the resource itself is not terminated); a UTF-8 BOM is dropped. */
static char* readOwnResource(int id, size_t* lengthOut)
{
    HRSRC resource;
    HGLOBAL handle;
    DWORD size;
    const unsigned char* data;
    size_t skip = 0;
    char* copy;

    if (lengthOut)
        *lengthOut = 0;

    resource = FindResourceA(GetModuleHandleA(NULL), MAKEINTRESOURCEA(id), RT_RCDATA);
    if (!resource)
        return NULL;

    handle = LoadResource(NULL, resource);
    if (!handle)
        return NULL;

    size = SizeofResource(NULL, resource);
    data = (const unsigned char*)LockResource(handle);
    if (!data || size == 0)
        return NULL;

    if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF)
        skip = 3;

    copy = (char*)malloc((size_t)size - skip + 1);
    if (!copy)
        return NULL;

    memcpy(copy, data + skip, (size_t)size - skip);
    copy[size - skip] = 0;

    if (lengthOut)
        *lengthOut = (size_t)size - skip;

    return copy;
}

/* minishell://newtab: the page shown for a new tab instead of an empty
 * about:blank. Content sits near the top like a search page, not centered.
 * The box submits through the shell (agavePostMessage), so the default search
 * engine and its attribution parameters stay host policy; the shell answers
 * "host:get:newtab" with the chrome's light/dark choice. The watermark is the
 * embedded assets/logo.svg (RCDATA 202): edit the SVG and rebuild, no code
 * change. */
static const char kNewTabHead[] =
"<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
"<meta name=\"color-scheme\" content=\"light dark\">"
"<title>New tab</title><style>"
":root{--bg:#fff;--fg:#202124;--muted:#5f6368;--line:#dfe1e5;--accent:#1a73e8;"
"--card:#fff;--wm-opacity:.04;--wm-filter:none}"
"@media (prefers-color-scheme:dark){:root{--bg:#202124;--fg:#e8eaed;--muted:#9aa0a6;"
"--line:#3c4043;--accent:#8ab4f8;--card:#292a2d;--wm-opacity:.08;--wm-filter:invert(1)}}"
"html[data-theme=light]{--bg:#fff;--fg:#202124;--muted:#5f6368;--line:#dfe1e5;"
"--accent:#1a73e8;--card:#fff;--wm-opacity:.04;--wm-filter:none}"
"html[data-theme=dark]{--bg:#202124;--fg:#e8eaed;--muted:#9aa0a6;--line:#3c4043;"
"--accent:#8ab4f8;--card:#292a2d;--wm-opacity:.08;--wm-filter:invert(1)}"
"*{box-sizing:border-box}"
"html,body{margin:0;min-height:100%}"
"body{min-height:100vh;display:flex;flex-direction:column;align-items:center;"
"background:var(--bg);color:var(--fg);font:16px/1.5 'Segoe UI',system-ui,sans-serif;"
"padding:clamp(56px,15vh,150px) 24px 48px}"
"main{width:min(640px,86vw);text-align:center;position:relative;z-index:1}"
"h1{font-size:44px;font-weight:600;letter-spacing:-.02em;margin:0 0 26px}"
"form{width:100%}"
"input{width:100%;padding:13px 20px;border:1px solid var(--line);border-radius:26px;"
"background:var(--card);color:var(--fg);font:inherit;font-size:17px;outline:none}"
"input:focus{border-color:var(--accent);box-shadow:0 1px 6px rgba(32,33,36,.2)}"
"p.hint{margin:16px 0 0;color:var(--muted);font-size:13px}"
".watermark{position:fixed;right:clamp(20px,4vw,56px);bottom:clamp(18px,4vh,48px);"
"width:min(24vmin,200px);opacity:var(--wm-opacity);filter:var(--wm-filter);"
"pointer-events:none;z-index:0}"
".watermark svg{display:block;width:100%;height:auto}"
"</style></head><body>";

static const char kNewTabTail[] =
"<main><h1>MiniShell</h1>"
"<form id=\"f\"><input id=\"q\" type=\"search\" autocomplete=\"off\" spellcheck=\"false\" "
"placeholder=\"Search the web or enter an address\" autofocus></form>"
"<p class=\"hint\">Search uses the default engine from Settings.</p></main>"
"<script>"
"var __hostId=0,__hostCb={};"
"function hostCall(verb,payload,cb){var id=++__hostId;if(cb)__hostCb[id]=cb;"
"try{agavePostMessage('host:'+verb+':'+id+':'+payload);}catch(e){}}"
"function hostDispatch(m){"
"if(m.slice(0,5)!=='host:')return false;"
"if(m.slice(5,11)==='event:'){var e=m.slice(11),c=e.indexOf(':');"
"if(e.slice(0,c===-1?e.length:c)==='theme')"
"document.documentElement.setAttribute('data-theme',e.slice(c+1)==='dark'?'dark':'light');"
"return true;}"
"var p=m.slice(5),c=p.indexOf(':');if(c<0)return true;"
"var id=+p.slice(0,c),r=p.slice(c+1),ok=r.charAt(0)==='1',payload=r.slice(2);"
"var cb=__hostCb[id];if(cb){delete __hostCb[id];cb(ok,payload);}return true;}"
"function setTheme(t){document.documentElement.setAttribute('data-theme',t==='dark'?'dark':'light');}"
"function submitQuery(){"
"var q=document.getElementById('q');var v=q.value.replace(/^\\s+|\\s+$/g,'');"
"if(!v)return;"
"hostCall('action','newtab.search|'+v);"
"}"
"document.getElementById('f').addEventListener('submit',function(e){"
"e.preventDefault();submitQuery();});"
"window.onAgaveMessage=function(m){hostDispatch(m);};"
"function boot(){"
"if(typeof agavePostMessage!=='function'){setTimeout(boot,60);return;}"
"hostCall('get','newtab',function(ok,json){"
"try{var o=JSON.parse(json);if(o.theme)setTheme(o.theme);}catch(e){}});"
"}"
"boot();"
"setTimeout(function(){try{document.getElementById('q').focus();}catch(e){}},0);"
"</script></body></html>";

/* Builds the new tab page into `out` (or just returns its length when cap is 0).
 * Same content as before, but the caller decides what to do with it. */
static int shellPageBuildNewTab(void* out, int cap)
{
    size_t logoLen = 0;
    char* logo = readOwnResource(IDR_NEWTAB_LOGO, &logoLen);
    size_t need = strlen(kNewTabHead) + strlen(kNewTabTail) +
                  (logo ? logoLen : 0) + 256;
    size_t used = 0;
    char* html = (char*)malloc(need);

    if (!html) {
        free(logo);
        return 0;
    }

    used += (size_t)_snprintf(html, need, "%s", kNewTabHead);

    if (logo && logoLen) {
        used += (size_t)_snprintf(html + used, need - used,
            "<div class=\"watermark\" aria-hidden=\"true\">%s</div>", logo);
    }

    used += (size_t)_snprintf(html + used, need - used, "%s", kNewTabTail);
    html[used < need ? used : need - 1] = 0;

    free(logo);

    if (out && cap > 0) {
        int n = (int)used < cap ? (int)used : cap;
        memcpy(out, html, (size_t)n);
    }

    free(html);
    return (int)used;
}

int shellPageFetch(const char* url, void* out, int cap)
{
    const char* blob = NULL;
    char* built = NULL;
    int len;

    if (!url || !url[0])
        return 0;

    if (!_stricmp(url, "minishell://settings.html")) {
        blob = kSettingsHtml;
    } else if (!_stricmp(url, "minishell://newtab.html")) {
        return shellPageBuildNewTab(out, cap);
    } else if (!_stricmp(url, "minishell://downloads.html")) {
        return shellDownloadsHtml(out, cap);
    } else {
        return 0;
    }

    len = (int)strlen(blob);

    if (out && cap > 0) {
        int n = len < cap ? len : cap;
        memcpy(out, blob, (size_t)n);
    }

    (void)built;
    return len;
}
