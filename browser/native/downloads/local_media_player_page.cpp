#include "local_media_player_page.h"

#include <QJsonDocument>
#include <QJsonObject>

#include "i18n/i18n.h"

namespace {

// Everything is inline and inert: the page loads nothing from elsewhere, and
// no file name is ever part of this document (names arrive as data and are
// shown as text).
QString documentStart() {
  return QStringLiteral(R"HTML(<!doctype html><html lang="{{i18n-lang}}" dir="ltr"><head><script>
let fullscreenRequests=Promise.resolve(), fullscreenSerial=0, fullscreenPending=0;
function applyEmbeddedFullscreen(on){
    if(document.documentElement.classList.contains('embedded-fullscreen')!==on){
      document.documentElement.classList.toggle('embedded-fullscreen',on);
      document.dispatchEvent(new Event('fullscreenchange'));
    }
}
// Keep Gecko's embedded widget in its Qt parent. A native Gecko chrome
// fullscreen transition cannot fullscreen that foreign parent window.
window.__daliniraEmbeddedFullscreen = function(mode) {
  if(mode==='state' && fullscreenPending) return fullscreenRequests;
  const serial=++fullscreenSerial;
  const previous=document.documentElement.classList.contains('embedded-fullscreen');
  if(mode!=='state') applyEmbeddedFullscreen(mode==='on');
  ++fullscreenPending;
  fullscreenRequests=fullscreenRequests.catch(()=>{}).then(async()=>{
    try {
      const r=await fetch('fullscreen/'+mode,{method:'POST',headers:{'X-DaliNira-Player':'1'}});
      if(!r.ok) throw new Error('Fullscreen request refused');
      const on=(await r.text())==='1';
      if(serial===fullscreenSerial) applyEmbeddedFullscreen(on);
    } catch (_) { if(serial===fullscreenSerial) applyEmbeddedFullscreen(previous); }
    finally { --fullscreenPending; }
  });
  return fullscreenRequests;
};
document.addEventListener('keydown', e=>{ if(e.key==='Escape') window.__daliniraEmbeddedFullscreen('off'); });
setInterval(()=>{ if(document.documentElement.classList.contains('embedded-fullscreen')) window.__daliniraEmbeddedFullscreen('state'); },500);
</script><meta charset="utf-8">
<title>{{i18n:menu.media_player}}</title>
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; media-src 'self' blob:; img-src data:; connect-src 'self'; base-uri 'none'; form-action 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'">
<style>
html,body{height:100%;margin:0;background:#0d1319;color:#edf3f8;font-family:system-ui,-apple-system,BlinkMacSystemFont,"Segoe UI",Roboto,sans-serif}
body{display:flex;flex-direction:column;overflow:hidden}
[hidden]{display:none!important}
.player-top-header{flex:none;height:44px;box-sizing:border-box;display:flex;align-items:center;gap:8px;padding:0 16px;background:#0f151c;border-bottom:1px solid #1e2836;z-index:100}
.header-filename{flex:1;font-size:13px;font-weight:500;color:#94a3b8;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;min-width:0}
.effects-btn,.external-btn{display:inline-flex;align-items:center;gap:7px;background:#242e39;color:#e9f0f7;border:1px solid #354352;border-radius:8px;padding:5px 12px;font:inherit;font-size:12px;font-weight:600;cursor:pointer;white-space:nowrap}
.effects-btn:hover,.external-btn:hover{background:#2d3a47;border-color:#4a5d70;color:#fff}
.effects-btn[aria-pressed="true"]{border-color:#38bdf8;color:#38bdf8}
button:focus-visible,[role=slider]:focus-visible{outline:2px solid #38bdf8;outline-offset:1px}
.menu-group{position:relative}
.menu{position:fixed;background:#0f1724;border:1px solid rgba(255,255,255,0.15);border-radius:8px;padding:4px 0;min-width:120px;box-shadow:0 8px 24px rgba(0,0,0,0.7);z-index:300;max-height:calc(100vh - 16px);overflow:auto;box-sizing:border-box}
.menu button{display:flex;align-items:center;gap:8px;width:100%;box-sizing:border-box;background:none;border:0;text-align:start;padding:6px 14px;font:inherit;font-size:12px;color:#b6c2cf;cursor:pointer;white-space:nowrap}
.menu button:hover,.menu button:focus-visible{background:rgba(255,255,255,0.1);color:#fff}
.menu button.active,.menu button[aria-checked="true"]{color:#38bdf8;font-weight:600}
.menu [role=menuitemcheckbox]::before{content:"";width:12px}
.menu [role=menuitemcheckbox][aria-checked="true"]::before{content:"✓"}
.menu .heading{padding:8px 14px 3px;font-size:11px;color:#7f8ea0}
#player{flex:1 1 auto;min-height:0;display:flex;flex-direction:column;align-items:center;text-align:center;padding:0 16px;box-sizing:border-box}
.library #player,body:not(.library) #library{display:none}
.art{flex:none;margin:auto auto min(22px,2.4vh);width:min(220px,25vh);height:min(220px,25vh);overflow:hidden;border-radius:24px;background:linear-gradient(145deg,#244b69,#101820);display:grid;place-items:center;font-size:62px;color:#8ac7f8;box-shadow:0 18px 50px rgba(0,0,0,0.5);border:1px solid rgba(255,255,255,0.08);box-sizing:border-box}
.art img{width:100%;height:100%;object-fit:cover;display:block}
.title{flex:none;max-width:min(980px,92vw);font-size:20px;line-height:26px;font-weight:700;margin:0 0 6px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.kind{flex:none;color:#8da1b2;margin:0 0 min(18px,1.8vh);font-size:13px}
.media-container{flex:none;position:relative}
.play-failed .media-container{margin-bottom:0}
.media-container video{display:block;outline:none}
.audio-mode .media-container{width:min(860px,94vw)}
.audio-mode #media,.audio-mode #c-fs-btn{display:none}
.video-mode .media-container{width:min(1100px,92vw);border-radius:12px;overflow:hidden;background:#000;box-shadow:0 20px 50px rgba(0,0,0,0.6)}
.video-mode .media-container video{width:100%;max-height:62vh;background:#000}
.video-mode #player{overflow-y:auto}
.video-mode .art{position:fixed;top:56px;right:28px;width:180px;height:102px;margin:0;border-radius:12px;z-index:2;font-size:34px;box-shadow:0 10px 30px rgba(0,0,0,0.5)}
.video-mode .title{margin-top:auto;padding-top:14px}
@media(max-width:900px){.video-mode .art{top:50px;right:14px;width:128px;height:72px}}
.embedded-fullscreen .media-container{position:fixed;inset:0;width:100vw;height:100vh;margin:0;border-radius:0;z-index:200}
.embedded-fullscreen .media-container video{width:100%;height:100%;max-height:100vh;object-fit:contain}
.embedded-fullscreen .player-top-header{display:none}
.media-controls-bar{position:absolute;bottom:12px;left:16px;right:16px;height:44px;background:rgba(15,22,32,0.92);backdrop-filter:blur(20px);border:1px solid rgba(255,255,255,0.14);border-radius:12px;display:flex;align-items:center;gap:8px;padding:0 12px;box-shadow:0 8px 32px rgba(0,0,0,0.65);z-index:20;transition:opacity 0.28s ease,transform 0.28s ease;user-select:none}
.audio-mode .media-controls-bar{position:relative;bottom:auto;left:auto;right:auto;height:48px;border-radius:14px;box-shadow:0 12px 36px rgba(0,0,0,0.5)}
.video-mode .media-controls-bar.idle{opacity:0;pointer-events:none;transform:translateY(14px)}
.media-container.idle-cursor,.media-container.idle-cursor *{cursor:none!important}
.m-btn{flex:none;background:transparent;border:none;color:#cbd5e1;width:32px;height:32px;border-radius:8px;display:flex;align-items:center;justify-content:center;cursor:pointer;padding:0}
.m-btn:hover{background:rgba(255,255,255,0.12);color:#fff}
.m-btn:disabled{opacity:0.35;cursor:default;background:none}
.m-btn.active,.m-play-btn{color:#38bdf8}
.m-play-btn:hover{background:rgba(56,189,248,0.2)}
.m-time{font-size:11px;font-family:monospace,system-ui;color:#94a3b8;min-width:36px;text-align:center}
.m-timeline{flex:1;min-width:24px;height:24px;display:flex;align-items:center;cursor:pointer;position:relative}
.m-timeline-track{width:100%;height:4px;background:rgba(255,255,255,0.18);border-radius:2px;position:relative}
.m-timeline:hover .m-timeline-track{height:6px}
.m-timeline-buffer{position:absolute;top:0;left:0;bottom:0;width:0;background:rgba(255,255,255,0.28);border-radius:2px}
.m-timeline-played{position:absolute;top:0;left:0;bottom:0;width:0;background:#38bdf8;border-radius:2px}
.m-timeline-thumb{position:absolute;top:50%;left:0;width:12px;height:12px;background:#fff;border-radius:50%;transform:translate(-50%,-50%) scale(0);box-shadow:0 2px 6px rgba(0,0,0,0.5);transition:transform 0.15s ease}
.m-timeline:hover .m-timeline-thumb{transform:translate(-50%,-50%) scale(1)}
.m-vol-group{display:flex;align-items:center;position:relative}
.m-vol-slider-wrap{width:0;overflow:hidden;display:flex;align-items:center;opacity:0;transition:width 0.24s,opacity 0.2s,margin 0.2s}
.m-vol-group:hover .m-vol-slider-wrap,.m-vol-group:focus-within .m-vol-slider-wrap,.m-vol-group.active .m-vol-slider-wrap{width:76px;opacity:1;margin-left:6px;margin-right:4px}
.m-vol-bar{width:76px;height:24px;padding:0 6px;box-sizing:border-box;display:flex;align-items:center;cursor:pointer}
.m-vol-track{width:100%;height:4px;background:rgba(255,255,255,0.22);border-radius:2px;position:relative}
.m-vol-played{position:absolute;top:0;left:0;bottom:0;width:100%;background:#38bdf8;border-radius:2px}
.m-vol-thumb{position:absolute;top:50%;left:100%;width:12px;height:12px;background:#fff;border-radius:50%;transform:translate(-50%,-50%);box-shadow:0 1px 5px rgba(0,0,0,0.6)}
.player-note{flex:none;color:#ff9aa5;margin:12px 0 0;font-size:14px}
.external-btn{flex:none;margin:min(18px,1.8vh) 0 auto;padding:6px 14px}
.play-failed .external-btn{background:#2476c7;border-color:#2476c7;color:#fff}
/* Below the "Open" button, over the page and see-through. */
#list-box{position:fixed;top:52px;right:16px;width:min(380px,calc(100vw - 32px));max-height:60vh;box-sizing:border-box;display:flex;flex-direction:column;border:1px solid rgba(148,180,212,0.28);border-radius:14px;background:rgba(15,23,33,0.62);backdrop-filter:blur(14px);box-shadow:0 18px 50px rgba(0,0,0,0.5);overflow:hidden;text-align:start;z-index:150}
.list-open.video-mode .art,.library #list-box,.embedded-fullscreen #list-box{display:none}
#list-box header{flex:none;display:flex;align-items:center;gap:6px;height:36px;padding:0 8px 0 14px;font-size:12px;font-weight:600;color:#b6c5d3;border-bottom:1px solid rgba(148,180,212,0.2)}
#list-box header span:first-child{flex:1}
#list-clear,#list-close{background:none;border:0;color:#94a3b8;font:inherit;cursor:pointer;padding:4px 6px;border-radius:6px}
#list-clear:hover,#list-close:hover{color:#fff;background:rgba(255,255,255,0.1)}
#list{scrollbar-width:thin;scrollbar-color:#4a5d70 transparent;flex:1 1 auto;min-height:0;overflow-y:auto;margin:0;padding:0;list-style:none}
.row{display:flex;align-items:center;height:34px;padding-inline-end:6px}
.row:hover{background:rgba(255,255,255,0.05)}
.row-play{flex:1;min-width:0;height:100%;display:flex;align-items:center;gap:10px;background:none;border:0;color:#cbd5e1;font:inherit;font-size:13px;cursor:pointer;text-align:start;padding:0 8px}
.row-number{flex:none;width:30px;text-align:end;color:#7f8ea0;font-size:12px;font-variant-numeric:tabular-nums}
.row-title{flex:1;min-width:0;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}
.row-time{flex:none;color:#7f8ea0;font-size:12px;font-variant-numeric:tabular-nums}
.row.playing .row-play,.row.playing .row-number{color:#38bdf8;font-weight:600}
.row.failed .row-title{color:#8d7f86;text-decoration:line-through}
.row.failed .row-time{color:#ff9aa5}
.row-remove{flex:none;width:26px;height:26px;border:0;border-radius:6px;background:none;color:#7f8ea0;font-size:13px;cursor:pointer}
.row-remove:hover{background:rgba(255,255,255,0.12);color:#fff}
#bars{flex:0 1000 min(27vh,300px);min-height:0;width:calc(100% - 16px);margin:0 8px 10px}
body:not(.bars-on) #bars{display:none}
#message{position:fixed;left:50%;bottom:18px;transform:translateX(-50%);max-width:88vw;padding:9px 16px;border-radius:10px;background:#1b2632;border:1px solid #38506a;color:#e9f0f7;font-size:13px;box-shadow:0 8px 30px rgba(0,0,0,0.6);z-index:250}
.dropping::after{content:"";position:fixed;inset:6px;border:2px dashed #70b4f4;border-radius:12px;pointer-events:none;z-index:400}
#library{flex:1 1 auto;overflow-y:auto;padding:20px 18px 28px}
#library>div{max-width:900px;margin:0 auto}
#library h1{margin:0 0 12px;font-size:24px}
.drop-card{border:1px dashed #3a4a5a;border-radius:12px;background:#181f28;padding:24px 20px;text-align:center;color:#9eabba;font-size:13px}
.drop-card p{margin:0 0 12px}
.big-btn{vertical-align:middle;display:inline-flex;align-items:center;gap:8px;min-height:38px;padding:6px 16px;border-radius:9px;border:1px solid #354352;background:#242e39;color:#e9f0f7;font:inherit;font-size:13px;font-weight:700;cursor:pointer;margin:0 4px}
.big-btn.main{background:#2476c7;border-color:#2476c7;color:#fff}
#library h2{margin:16px 0 10px;color:#8ab4f8;font-size:11px;letter-spacing:1px}
#downloads{display:flex;flex-direction:column;gap:6px;color:#9eabba;font-size:13px}
.download{display:flex;align-items:center;gap:12px;padding:10px 14px;border-radius:10px;background:#151c24}
.download div{flex:1;min-width:0}
.download b{display:block;color:#edf3f8;font-size:14px;overflow-wrap:anywhere}
.download .big-btn{min-height:32px;font-weight:600;margin:0}
@media(prefers-color-scheme:light){
.library,.library #library{background:#f4f7fa;color:#17212c}
.library .player-top-header{background:#fff;border-color:#d5dde5}
.library .effects-btn,.library .big-btn:not(.main){background:#eef2f6;color:#17212c;border-color:#cbd5df}
.library .effects-btn[aria-pressed="true"]{color:#1764a8;border-color:#1764a8}
.library .drop-card{background:#fff;border-color:#b7c4d0;color:#5d6b79}
.library .download{background:#fff}.library .download b{color:#17212c}.library #downloads{color:#5d6b79}
.library #library h2{color:#1764a8}
}
@media(max-width:620px){#c-rewind-btn,#c-forward-btn,.effects-btn span{display:none}.media-controls-bar{gap:3px;padding:0 6px}}
@media(max-height:680px){.kind,body:not(.play-failed) .external-btn{display:none}.audio-mode .media-container{margin-bottom:auto}.art{border-radius:16px;font-size:40px}}
@media(max-height:520px){.audio-mode .art{display:none}.audio-mode .title{margin-top:auto;font-size:16px;padding-top:6px}}
</style></head>)HTML");
}

QString documentBody() {
  return QStringLiteral(R"HTML(<body class="audio-mode library">
<header class="player-top-header" id="player-header">
  <div class="header-filename" id="file-name" dir="auto"></div>
  <button type="button" class="effects-btn" id="downloads-btn" aria-pressed="false" hidden>
    <svg viewBox="0 0 24 24" width="15" height="15"><path fill="currentColor" d="M5 20h14v-2H5v2zM19 9h-4V3H9v6H5l7 7 7-7z"/></svg><span>{{i18n:newtab.downloads}}</span>
  </button>
  <button type="button" class="effects-btn" id="open-btn" aria-haspopup="menu" title="{{i18n:media_player.open}}">
    <svg viewBox="0 0 24 24" width="15" height="15"><path fill="currentColor" d="M20 6h-8l-2-2H4c-1.1 0-2 .9-2 2v12c0 1.1.9 2 2 2h16c1.1 0 2-.9 2-2V8c0-1.1-.9-2-2-2zm0 12H4V8h16v10z"/></svg><span>{{i18n:media_player.open}}</span>
    <svg viewBox="0 0 24 24" width="12" height="12"><path fill="currentColor" d="M7 10l5 5 5-5z"/></svg>
  </button>
  <button type="button" class="effects-btn" id="header-effects-btn" title="{{i18n:menu.audio_effects}}">
    <svg viewBox="0 0 24 24" width="15" height="15"><path fill="currentColor" d="M3 17v2h6v-2H3zM3 5v2h10V5H3zm10 16v-2h8v-2h-8v-2h-2v6h2zM7 9v2H3v2h4v2h2V9H7zm14 4v-2H11v2h10zm-6-4h2V7h4V5h-4V3h-2v6z"/></svg><span>{{i18n:menu.audio_effects}}</span>
  </button>
</header>
<div class="menu" id="open-menu" role="menu" hidden>
  <button type="button" role="menuitem" id="add-files">{{i18n:media_player.add_files}}</button>
  <button type="button" role="menuitem" id="add-folder">{{i18n:media_player.add_folder}}</button>
</div>
<section id="library"><div>
  <h1>{{i18n:menu.media_player}}</h1>
  <div class="drop-card"><p>{{i18n:media_player.drop_hint}}</p>
    <button type="button" class="big-btn main" id="library-files">
      <svg viewBox="0 0 24 24" width="16" height="16"><path fill="currentColor" d="M20 6h-8l-2-2H4c-1.1 0-2 .9-2 2v12c0 1.1.9 2 2 2h16c1.1 0 2-.9 2-2V8c0-1.1-.9-2-2-2zm0 12H4V8h16v10z"/></svg>{{i18n:media_player.open_file}}</button>
    <button type="button" class="big-btn" id="library-folder">{{i18n:media_player.add_folder}}</button>
  </div>
  <h2>{{i18n:media_player.downloaded}}</h2>
  <div id="downloads"></div>
</div></section>
<main id="player">
  <div class="art"><img id="cover" alt="{{i18n:media_player.album_cover}}" hidden><span id="cover-placeholder">♫</span></div>
  <h1 class="title" id="title" dir="auto"></h1><p class="kind" id="kind"></p>
  <div class="media-container" id="media-container"><video id="media" preload="metadata" playsinline disablepictureinpicture></video>
    <div class="media-controls-bar" id="media-controls-bar">
      <button type="button" class="m-btn" id="c-prev-btn" title="{{i18n:media_player.previous}}" aria-label="{{i18n:media_player.previous}}">
        <svg viewBox="0 0 24 24" width="20" height="20"><path fill="currentColor" d="M6 6h2v12H6zm3.5 6l8.5 6V6z"/></svg></button>
      <button type="button" class="m-btn" id="c-rewind-btn" title="{{i18n:media_player.rewind}}" aria-label="{{i18n:media_player.rewind}}">
        <svg viewBox="0 0 24 24" width="20" height="20"><path fill="currentColor" d="M12 5V1L7 6l5 5V7c3.31 0 6 2.69 6 6s-2.69 6-6 6-6-2.69-6-6H4c0 4.42 3.58 8 8 8s8-3.58 8-8-3.58-8-8-8z"/><text x="12" y="14.5" font-size="7" font-weight="bold" text-anchor="middle" fill="currentColor" font-family="system-ui, sans-serif">15</text></svg></button>
      <button type="button" class="m-btn m-play-btn" id="c-play-btn" title="{{i18n:media_player.play}}">
        <svg id="c-ico-play" viewBox="0 0 24 24" width="22" height="22"><path fill="currentColor" d="M8 5v14l11-7z"/></svg>
        <svg id="c-ico-pause" viewBox="0 0 24 24" width="22" height="22" style="display:none"><path fill="currentColor" d="M6 19h4V5H6v14zm8-14v14h4V5h-4z"/></svg></button>
      <button type="button" class="m-btn" id="c-forward-btn" title="{{i18n:media_player.forward}}" aria-label="{{i18n:media_player.forward}}">
        <svg viewBox="0 0 24 24" width="20" height="20"><path fill="currentColor" d="M12 5V1l5 5-5 5V7c-3.31 0-6 2.69-6 6s2.69 6 6 6 6-2.69 6-6h2c0 4.42-3.58 8-8 8s-8-3.58-8-8 3.58-8 8-8z"/><text x="12" y="14.5" font-size="7" font-weight="bold" text-anchor="middle" fill="currentColor" font-family="system-ui, sans-serif">15</text></svg></button>
      <button type="button" class="m-btn" id="c-next-btn" title="{{i18n:media_player.next}}" aria-label="{{i18n:media_player.next}}">
        <svg viewBox="0 0 24 24" width="20" height="20"><path fill="currentColor" d="M6 18l8.5-6L6 6v12zM16 6v12h2V6h-2z"/></svg></button>
      <span class="m-time" id="c-time-cur">00:00</span>
      <div class="m-timeline" id="c-timeline"><div class="m-timeline-track">
        <div class="m-timeline-buffer" id="c-timeline-buf"></div><div class="m-timeline-played" id="c-timeline-prog"></div><div class="m-timeline-thumb" id="c-timeline-thumb"></div>
      </div></div>
      <span class="m-time" id="c-time-dur">00:00</span>
      <div class="m-vol-group" id="c-vol-group">
        <button type="button" class="m-btn" id="c-vol-btn" title="{{i18n:media_player.mute}}">
          <svg id="c-vol-ico-high" viewBox="0 0 24 24" width="18" height="18"><path fill="currentColor" d="M3 9v6h4l5 5V4L7 9H3zm13.5 3c0-1.77-1.02-3.29-2.5-4.03v8.05c1.48-.73 2.5-2.25 2.5-4.02zM14 3.23v2.06c2.89.86 5 3.54 5 6.71s-2.11 5.85-5 6.71v2.06c4.01-.91 7-4.49 7-8.77s-2.99-7.86-7-8.77z"/></svg>
          <svg id="c-vol-ico-mute" viewBox="0 0 24 24" width="18" height="18" style="display:none"><path fill="currentColor" d="M16.5 12c0-1.77-1.02-3.29-2.5-4.03v2.21l2.45 2.45c.03-.2.05-.41.05-.63zm2.5 0c0 .94-.2 1.82-.54 2.64l1.51 1.51C20.63 14.91 21 13.5 21 12c0-4.28-2.99-7.86-7-8.77v2.06c2.89.86 5 3.54 5 6.71zM4.27 3L3 4.27 7.73 9H3v6h4l5 5v-6.73l4.25 4.25c-.67.52-1.42.93-2.25 1.18v2.06c1.38-.31 2.63-.95 3.69-1.81L19.73 21 21 19.73l-9-9L4.27 3zM12 4L9.91 6.09 12 8.18V4z"/></svg></button>
        <div class="m-vol-slider-wrap"><div class="m-vol-bar" id="c-vol-bar" role="slider" tabindex="0" aria-label="{{i18n:media_player.mute}}" aria-valuenow="1" aria-valuemin="0" aria-valuemax="1">
          <div class="m-vol-track" id="c-vol-track"><div class="m-vol-played" id="c-vol-prog"></div><div class="m-vol-thumb" id="c-vol-thumb"></div></div></div></div>
      </div>
      <button type="button" class="m-btn" id="c-bars-btn" aria-haspopup="menu" title="{{i18n:audio.spectrum_toggle}}" aria-label="{{i18n:audio.spectrum_toggle}}" hidden>
        <svg viewBox="0 0 24 24" width="18" height="18"><path fill="currentColor" d="M2 14h2.5v6H2zM6.4 9h2.5v11H6.4zM10.8 4h2.5v16h-2.5zM15.2 9h2.5v11h-2.5zM19.5 14H22v6h-2.5z"/></svg></button>
      <button type="button" class="m-btn" id="c-gear-btn" aria-haspopup="menu" title="{{i18n:media_player.speed}}" aria-label="{{i18n:media_player.speed}}">
        <svg viewBox="0 0 24 24" width="18" height="18"><path fill="currentColor" d="M19.14 12.94c.04-.3.06-.61.06-.94 0-.32-.02-.64-.07-.94l2.03-1.58c.18-.14.23-.41.12-.61l-1.92-3.32c-.12-.22-.37-.29-.59-.22l-2.39.96c-.5-.38-1.03-.7-1.62-.94l-.36-2.54c-.04-.24-.24-.41-.48-.41h-3.84c-.24 0-.43.17-.47.41l-.36 2.54c-.59.24-1.13.57-1.62.94l-2.39-.96c-.22-.08-.47 0-.59.22L2.74 8.87c-.12.21-.08.47.12.61l2.03 1.58c-.05.3-.09.63-.09.94s.02.64.07.94l-2.03 1.58c-.18.14-.23.41-.12.61l1.92 3.32c.12.22.37.29.59.22l2.39-.96c.5.38 1.03.7 1.62.94l.36 2.54c.05.24.24.41.48.41h3.84c.24 0 .44-.17.47-.41l.36-2.54c.59-.24 1.13-.56 1.62-.94l2.39.96c.22.08.47 0 .59-.22l1.92-3.32c.12-.22.07-.47-.12-.61l-2.01-1.58zM12 15.6c-1.98 0-3.6-1.62-3.6-3.6s1.62-3.6 3.6-3.6 3.6 1.62 3.6 3.6-1.62 3.6-3.6 3.6z"/></svg></button>
      <button type="button" class="m-btn" id="c-fs-btn" title="{{i18n:media_player.fullscreen}}" aria-label="{{i18n:media_player.fullscreen}}">
        <svg id="c-ico-fs-enter" viewBox="0 0 24 24" width="18" height="18"><path fill="currentColor" d="M7 14H5v5h5v-2H7v-3zm-2-4h2V7h3V5H5v5zm12 7h-3v2h5v-5h-2v3zM14 5v2h3v3h2V5h-5z"/></svg>
        <svg id="c-ico-fs-exit" viewBox="0 0 24 24" width="18" height="18" style="display:none"><path fill="currentColor" d="M5 16h3v3h2v-5H5v2zm3-8H5v2h5V5H8v3zm6 11h2v-3h3v-2h-5v5zm2-11V5h-2v5h5V8h-3z"/></svg></button>
      <button type="button" class="m-btn" id="c-list-btn" aria-pressed="false" title="{{i18n:media_player.show_list}}" aria-label="{{i18n:media_player.show_list}}">
        <svg viewBox="0 0 24 24" width="20" height="20"><path fill="currentColor" d="M15 6H3v2h12V6zm0 4H3v2h12v-2zM3 16h8v-2H3v2zM17 6v8.18A3 3 0 1 0 19 17V8h3V6h-5z"/></svg></button>
    </div>
  </div>
  <p id="error" class="player-note" role="alert" hidden></p><p id="play-error" class="player-note" role="alert" hidden>{{i18n:media_player.play_failed}}</p><p id="no-picture" class="player-note" hidden>{{i18n:media_player.no_picture}}</p>
  <button type="button" id="external-open" class="external-btn">{{i18n:media_player.open_external}}</button>
  <canvas id="bars" aria-hidden="true"></canvas>
</main>
<section id="list-box" hidden><header><span id="list-title"></span><span id="adding" hidden>{{i18n:media_player.adding}}</span><button type="button" id="list-clear">{{i18n:media_player.clear}}</button><button type="button" id="list-close" title="{{i18n:media_player.hide_list}}" aria-label="{{i18n:media_player.hide_list}}">✕</button></header><ol id="list"></ol></section>
<div class="menu" id="speed-menu" role="menu" hidden></div>
<div class="menu" id="bars-menu" role="menu" hidden></div>
<div id="message" role="status" hidden></div>
<script>
)HTML");
}

QString playerScript() {
  return QStringLiteral(R"HTML('use strict';
const T=@@TEXTS@@;
const $=id=>document.getElementById(id);
const m=$('media');
// Everything the page asks for goes by an item's number: it knows no path.
const post=path=>fetch(path,{method:'POST',headers:{'X-DaliNira-Player':'1'}});
function fmtTime(s){
  if(!isFinite(s) || s<0) return '00:00';
  const all=Math.floor(s), h=Math.floor(all/3600), two=n=>String(n).padStart(2,'0');
  return (h>0?h+':':'')+two(Math.floor(all%3600/60))+':'+two(all%60);
}
const isVideo=()=>document.body.classList.contains('video-mode');

// A menu above or below its button, inside the window whatever its size.
function menuOf(button,menu){
  const close=()=>{ menu.hidden=true; button.setAttribute('aria-expanded','false'); };
  button.setAttribute('aria-expanded','false');
  button.addEventListener('click',()=>{
    if(!menu.hidden) { close(); return; }
    menu.hidden=false; button.setAttribute('aria-expanded','true');
    const at=button.getBoundingClientRect(), size=menu.getBoundingClientRect();
    const above=at.top-size.height-8, top=button.closest('header') || above<8 ? at.bottom+6 : above;
    menu.style.top=Math.max(8,Math.min(top,innerHeight-size.height-8))+'px';
    menu.style.left=Math.max(8,Math.min(at.right-size.width,innerWidth-size.width-8))+'px';
  });
  document.addEventListener('mousedown',e=>{ if(!menu.contains(e.target) && !button.contains(e.target)) close(); });
  document.addEventListener('keydown',e=>{ if(e.key==='Escape') close(); });
  addEventListener('resize',close);
  return {close, get open(){ return !menu.hidden; }};
}

// --- one file ---------------------------------------------------------------
// The same element plays every file of the list, so its sound effects, volume
// and speed stay as they are.
const engine=(()=>{
  const enginePlay=m.play.bind(m);
  const time=Object.getOwnPropertyDescriptor(HTMLMediaElement.prototype,'currentTime');
  // Files the engine cannot play: the browser converts them while they
  // play. The page then sees one long file: the time and length below are
  // the file's, each jump starts a new stream.
  let serial=0, base='', info=null, converting=false, offset=0, target=-1, wanted=false, timer=0, reached=0, speed=1;
  let leaving=true, stuck=0, stuckAt=0;
  const session=navigator.mediaSession;
  const seekActions=['seekto','seekbackward','seekforward'];
  const failed=own=>err=>{
    // Play was pressed and nothing plays: say so.
    if(own!==serial || (err && err.name==='AbortError')) return;
    problem(!!m.error || (err && err.name==='NotSupportedError'));
  };
  const begin=()=>enginePlay().catch(failed(serial));

  async function ask(){
    const own=serial;
    for(let i=0; !info && i<100 && own===serial; ++i) {
      const answer=await fetch(base+'convert',{cache:'no-store'});
      if(own!==serial) break;
      if(answer.status===200) { const found=await answer.json(); if(own===serial) info=found; }
      else await new Promise(resolve=>setTimeout(resolve,150));
    }
    return own===serial && info || {ok:false};
  }
  async function jump(){
    const at=target, own=serial;
    let from=at;
    try { from=Number(await (await fetch(base+'keyframe?t='+at.toFixed(3))).text()); } catch(_) {}
    if(own!==serial || at!==target) return;
    offset=Number.isFinite(from)?from:at; target=-1; reached=offset;
    m.src=base+'stream?t='+offset.toFixed(3);
    m.playbackRate=speed;
    if(wanted) begin();
  }
  function seek(to,wait){
    if(target<0) wanted=wanted||!m.paused;
    target=Math.max(0,Math.min(to,Math.max(0,info.duration-0.5)));
    clearTimeout(timer); timer=setTimeout(jump,wait);
  }
  async function start(){
    const own=serial, found=await ask();
    if(own!==serial) return;
    if(!found.ok) {
      converting='failed';
      problem(true, found.reason==='no-ffmpeg');
      return;
    }
    converting=true;
    const at=time.get.call(m)||0;
    Object.defineProperty(m,'currentTime',{configurable:true,get:()=>target>=0?target:offset+time.get.call(m),set:to=>seek(Number(to)||0,200)});
    if(info.duration>0) Object.defineProperty(m,'duration',{configurable:true,get:()=>info.duration});
    Object.defineProperty(m,'buffered',{configurable:true,get:()=>({length:0})});
    if(session && info.duration>0) {
      session.setActionHandler('seekto',e=>{ m.currentTime=e.seekTime; });
      session.setActionHandler('seekbackward',e=>{ m.currentTime-=e.seekOffset||10; });
      session.setActionHandler('seekforward',e=>{ m.currentTime+=e.seekOffset||10; });
    }
    m.dataset.converted='true';
    seek(at,0);
  }
  // A problem to show, unless a conversion takes over.
  function problem(unsupported,noFfmpeg){
    if(leaving || converting==='starting') return;
    if(converting===false) { converting='starting'; start(); return; }
    clearTimeout(stuck);
    wanted=false;
    m.pause();
    list.problem(unsupported,noFfmpeg);
  }
  function watch(){
    clearTimeout(stuck); stuckAt=m.currentTime;
    const own=serial;
    stuck=setTimeout(()=>{ if(own===serial && !m.paused && !m.ended && m.currentTime===stuckAt) problem(!!m.error); },6000);
  }
  m.addEventListener('error',()=>{ if(m.error) problem(true); });
  m.addEventListener('ratechange',()=>{ if(m.readyState>0) speed=m.playbackRate; });
  m.addEventListener('play',watch);
  m.addEventListener('seeked',()=>{ if(!m.paused) watch(); });
  m.addEventListener('pause',()=>{ clearTimeout(stuck); if(target<0 && !m.ended && !leaving) wanted=false; });
  m.addEventListener('timeupdate',()=>{
    if(leaving) return;
    if(target<0 && !m.ended) reached=m.currentTime;
    if(converting===true && info.duration>0 && session)
      try { session.setPositionState({duration:info.duration,playbackRate:m.playbackRate||1,position:Math.min(m.currentTime,info.duration)}); } catch(_) {}
    if(m.paused || m.readyState<2 || m.currentTime===stuckAt || m.error) return;
    clearTimeout(stuck);
    list.works(isVideo() && m.readyState>=2 && !m.videoWidth);
  });
  // It plays, but without its picture or its sound.
  m.addEventListener('loadeddata',async()=>{
    if(leaving || converting || (m.mozHasAudio!==false && (!isVideo() || m.videoWidth))) return;
    const own=serial, found=await ask();
    if(own===serial && !converting && found.ok && ((found.picture && !m.videoWidth) || (found.sound && m.mozHasAudio===false))) problem(true);
  });
  m.addEventListener('ended',()=>{
    if(leaving || (converting===true && target>=0)) return;
    // The conversion broke off long before the end (then the engine jumps to it).
    if(converting===true && Math.max(reached,offset)<info.duration*0.9-3) { problem(true); return; }
    wanted=false;
    list.ended();
  });

  const nativePlay=()=>{
    wanted=true;
    if(converting==='starting' || (converting===true && target>=0)) return Promise.resolve();
    if(converting===true && m.ended) { seek(0,0); return Promise.resolve(); }
    return enginePlay();
  };
  const pause=ms=>new Promise(resolve=>setTimeout(resolve,ms));
  const routed=async(timeout)=>{
    const controller=new AbortController(), timer=setTimeout(()=>controller.abort(),timeout);
    try { return (await fetch('audio-ready',{signal:controller.signal})).status===204; }
    catch(_) { return false; }
    finally { clearTimeout(timer); }
  };
  // The sound effects get a moment to be ready. Without them a file plays
  // too: Play pressed meanwhile starts when the wait is over.
  const started=(async()=>{
    for(const end=Date.now()+2000; Date.now()<end; await pause(100)) if(await routed(500)) return true;
    return false;
  })();
  m.play=()=>{ wanted=true; return started.then(()=>wanted?nativePlay():undefined); };
  (async()=>{
    let effects=await started;
    m.dataset.audioReady=String(effects);
    m.play=nativePlay;
    for(let attempt=0; !effects && attempt<20; ++attempt) { await pause(1000); effects=await routed(1000); }
    m.dataset.audioReady=String(effects);
  })();

  // Leaves the file: from here on nothing about it matters.
  function leave(){
    ++serial; leaving=true;
    clearTimeout(timer); clearTimeout(stuck);
    info=null; converting=false; offset=0; target=-1; reached=0; wanted=false;
    delete m.currentTime; delete m.duration; delete m.buffered; delete m.dataset.converted;
    if(session) { for(const action of seekActions) session.setActionHandler(action,null); try { session.setPositionState(); } catch(_) {} }
    m.pause();
  }
  return {
    leave,
    load(item,play){
      leave();
      base='i/'+item.id+'/';
      m.src=base+'media';
      m.playbackRate=speed;
      leaving=false;
      if(play) m.play().catch(failed(serial));
    },
    unload(){ leave(); base=''; m.removeAttribute('src'); m.load(); },
    get base(){ return base; },
    get busy(){ return !leaving && (wanted || (!m.paused && !m.ended)); },
  };
})();

// --- the list ---------------------------------------------------------------
const list=(()=>{
  let items=[], current=0, choice=0, choosing=false, library=true;
  let seenStart=0, seenMessage=0, seenDownloads=0, seenBars=0, messageTimer=0, coverTimer=0;
  const rows=new Map(), box=$('list');
  const find=id=>items.find(item=>item.id===id);
  // The next one that can be played, in one direction only: never in a circle.
  function beside(step,from=current){
    for(let i=items.findIndex(item=>item.id===from)+step; i>=0 && i<items.length; i+=step) if(!items[i].failed) return items[i];
    return null;
  }
  const set=(node,text)=>{ if(node.textContent!==text) node.textContent=text; };

  function buildRow(item){
    const element=document.createElement('li'), play=document.createElement('button'), remove=document.createElement('button');
    const [number,title,time]=['row-number','row-title','row-time'].map(name=>{ const span=document.createElement('span'); span.className=name; play.append(span); return span; });
    element.className='row'; play.className='row-play'; play.type='button'; remove.className='row-remove'; remove.type='button';
    title.dir='auto'; title.textContent=item.title; play.title=item.file;
    remove.textContent='✕'; remove.title=T.remove; remove.setAttribute('aria-label',T.remove+': '+item.title);
    play.addEventListener('click',()=>{ const own=find(item.id); if(own) choose(own,true); });
    remove.addEventListener('click',()=>post('remove/'+item.id));
    element.append(play,remove);
    return {element,play,number,time};
  }
  function render(){
    set($('list-title'),T.list.replace('%1',items.length));
    const known=new Set(items.map(item=>item.id));
    for(const [id,row] of rows) if(!known.has(id)) { row.element.remove(); rows.delete(id); }
    items.forEach((item,i)=>{
      let row=rows.get(item.id);
      if(!row) rows.set(item.id,row=buildRow(item));
      if(box.children[i]!==row.element) box.insertBefore(row.element,box.children[i]||null);
      const now=item.id===current;
      row.element.classList.toggle('playing',now);
      row.element.classList.toggle('failed',!!item.failed);
      if(now) row.play.setAttribute('aria-current','true'); else row.play.removeAttribute('aria-current');
      set(row.number,now?'▶':String(i+1));
      const seconds=item.seconds || (now && isFinite(m.duration) ? m.duration : 0);
      set(row.time,item.failed?T.cannot_open:seconds>0?fmtTime(seconds):'');
    });
    const previous=beside(-1), next=beside(1);
    $('c-prev-btn').disabled=!previous; $('c-next-btn').disabled=!next;
    const session=navigator.mediaSession;
    if(session) {
      session.setActionHandler('previoustrack',current && previous ? ()=>step(-1) : null);
      session.setActionHandler('nexttrack',current && next ? ()=>step(1) : null);
    }
    $('downloads-btn').hidden=!items.length;
  }
  function showLibrary(on){
    library=on;
    document.body.classList.toggle('library',on);
    $('downloads-btn').setAttribute('aria-pressed',String(on));
    if(on) refreshDownloads();
    bars.apply();
  }
  // The list lies over the page, but not over the controls or the bars.
  function placeList(){
    const controls=$('media-controls-bar').getBoundingClientRect(), place=$('list-box').getBoundingClientRect(), under=$('bars').getBoundingClientRect();
    const end=controls.right>place.left-8 ? controls.top : under.height>0 ? under.top : innerHeight;
    $('list-box').style.maxHeight=Math.max(120,Math.floor(end-place.top-10))+'px';
  }
  function showList(on){
    $('list-box').hidden=!on;
    document.body.classList.toggle('list-open',on);
    $('c-list-btn').classList.toggle('active',on);
    $('c-list-btn').setAttribute('aria-pressed',String(on));
    if(on) placeList();
  }
  function hideProblem(){
    $('error').hidden=$('play-error').hidden=$('no-picture').hidden=true;
    document.body.classList.remove('play-failed');
  }
  // The cover, or a picture of the video, is found a moment later.
  function cover(base,attempt=0){
    clearTimeout(coverTimer);
    const image=$('cover');
    if(!attempt) { image.hidden=true; image.removeAttribute('src'); $('cover-placeholder').hidden=false; }
    const still=()=>base===engine.base;
    fetch(base+'artwork',{cache:'no-store'}).then(async answer=>{
      if(!still()) return;
      if(answer.status===202 && attempt<24) { coverTimer=setTimeout(()=>cover(base,attempt+1),500); return; }
      if(answer.status!==200) return;
      const bytes=await answer.blob();
      if(bytes.size>2*1024*1024) return;
      const reader=new FileReader();
      reader.onload=()=>{ if(still()) { image.src=reader.result; image.hidden=false; $('cover-placeholder').hidden=true; } };
      reader.readAsDataURL(bytes);
    }).catch(()=>{});
  }
  function show(item){
    if(!item.video && document.documentElement.classList.contains('embedded-fullscreen')) window.__daliniraEmbeddedFullscreen('off');
    document.body.classList.toggle('video-mode',item.video);
    document.body.classList.toggle('audio-mode',!item.video);
    $('title').textContent=item.title;
    $('file-name').textContent=item.file;
    $('kind').textContent=item.video?T.video_title:T.audio_title;
    $('cover-placeholder').textContent=item.video?'▶':'♫';
    if(navigator.mediaSession) navigator.mediaSession.metadata=new MediaMetadata({title:item.title});
    cover(engine.base);
    bars.file(!item.video);
    placeList();
    const row=rows.get(item.id);
    if(row) row.element.scrollIntoView({block:'nearest'});
  }
  async function choose(item,play){
    const own=++choice;
    choosing=play;
    // The last file ends with the browser's answer to this.
    engine.leave();
    bars.leave();
    hideProblem();
    const answer=await post('play/'+item.id).catch(()=>null);
    if(own!==choice) return;
    if(!answer || !answer.ok) {
      choosing=false;
      if(!answer || answer.status!==409) return;
      item.failed=true;
      const next=play && beside(1,item.id);
      if(next) { choose(next,true); return; }
      current=item.id;
      show(item); render(); sayProblem(true);
      return;
    }
    // (Only now is it known for sure: a song may be in a video's container.)
    item.video=await answer.text().catch(()=>'')==='video';
    if(own!==choice) return;
    choosing=false;
    current=item.id;
    engine.load(item,play);
    render();
    show(item);
  }
  function sayProblem(unsupported,noFfmpeg){
    $('error').textContent=noFfmpeg?T.needs_ffmpeg:T.unsupported;
    $('error').hidden=!unsupported; $('play-error').hidden=unsupported;
    document.body.classList.add('play-failed');
  }
  function step(by){ const item=beside(by); if(item) choose(item,true); }

  function apply(state){
    const before=items, playing=engine.busy || choosing;
    items=state.items;
    let removed=null;
    if(current && !find(current)) {
      const at=before.findIndex(item=>item.id===current);
      removed=before.slice(at+1).map(item=>find(item.id)).find(item=>item && !item.failed) || null;
      current=0; ++choice; choosing=false;
      if(!removed) { engine.unload(); bars.file(false); hideProblem(); }
    }
    $('adding').hidden=!state.adding;
    document.body.classList.toggle('dropping',!!state.dropping);
    render();
    let next=null, play=true;
    if(state.start && state.start.serial>seenStart) {
      seenStart=state.start.serial;
      if(state.start.now || !playing) next=find(state.start.id);
    }
    if(!next && removed) { next=removed; play=playing; }
    // The page was loaded anew, or the last file was taken out of the list.
    if(!next && !current && !choosing && items.length) { next=find(state.current) || items[items.length-1]; play=false; }
    if(next) { if(library && (play || !before.length)) showLibrary(false); choose(next,play); }
    // Something was added: the list shows itself.
    if(items.some(item=>!before.includes(item) && !before.some(known=>known.id===item.id)) && !(state.current && !before.length)) showList(true);
    if(!items.length) { showList(false); if(!library) { $('file-name').textContent=''; showLibrary(true); } }
    if(!items.length && navigator.mediaSession) navigator.mediaSession.metadata=null;
    if(state.downloads!==seenDownloads) { seenDownloads=state.downloads; if(library) refreshDownloads(); }
    if(state.bars!==seenBars) { seenBars=state.bars; bars.refresh(); }
    if(state.message && state.message.serial>seenMessage) {
      seenMessage=state.message.serial;
      const note=$('message');
      note.textContent=state.message.text; note.hidden=false;
      clearTimeout(messageTimer); messageTimer=setTimeout(()=>{ note.hidden=true; },8000);
    }
  }
  // One open request waits for the next change; nothing is asked meanwhile.
  async function start(){
    for(let version=0;;) {
      try {
        const answer=await fetch('state?v='+version,{cache:'no-store'});
        if(!answer.ok) throw new Error('no state');
        const state=await answer.json();
        version=state.version;
        apply(state);
      } catch(_) { await new Promise(resolve=>setTimeout(resolve,1000)); }
    }
  }

  async function refreshDownloads(){
    let found=[];
    try { found=await (await fetch('downloads',{cache:'no-store'})).json(); } catch(_) { return; }
    const place=$('downloads');
    place.replaceChildren(...found.map(entry=>{
      const row=document.createElement('div'), text=document.createElement('div'), name=document.createElement('b'), meta=document.createElement('span');
      row.className='download'; name.dir='auto'; name.textContent=entry.title; meta.textContent=entry.meta;
      text.append(name,meta);
      const button=(label,path)=>{
        const made=document.createElement('button');
        made.type='button'; made.className='big-btn'; made.textContent=label; made.setAttribute('aria-label',label+': '+entry.title);
        made.addEventListener('click',()=>post(path+entry.id));
        return made;
      };
      row.append(text,button(T.play,'downloads/play/'),button(T.add_to_list,'downloads/add/'));
      return row;
    }));
    if(!found.length) place.textContent=T.no_downloads;
  }

  $('c-prev-btn').addEventListener('click',()=>step(-1));
  $('c-next-btn').addEventListener('click',()=>step(1));
  $('c-list-btn').addEventListener('click',()=>showList($('list-box').hidden));
  $('list-close').addEventListener('click',()=>showList(false));
  addEventListener('resize',placeList);
  $('list-clear').addEventListener('click',()=>post('clear'));
  $('downloads-btn').addEventListener('click',()=>showLibrary(!library));
  const openMenu=menuOf($('open-btn'),$('open-menu'));
  for(const [id,path] of [['add-files','add/files'],['library-files','add/files'],['add-folder','add/folder'],['library-folder','add/folder']])
    $(id).addEventListener('click',()=>{ openMenu.close(); post(path); });
  $('header-effects-btn').addEventListener('click',()=>post('effects'));
  $('external-open').addEventListener('click',()=>post('external'));
  m.addEventListener('loadedmetadata',render);
  // Files reach the list through the browser, never through the page.
  for(const type of ['dragover','drop']) document.addEventListener(type,e=>e.preventDefault());

  return {
    start,
    get library(){ return library; },
    place:placeList,
    ended(){ step(1); },
    works(noPicture){
      const item=find(current);
      hideProblem();
      $('no-picture').hidden=!noPicture;
      if(item && item.failed) { item.failed=false; post('works/'+item.id); render(); }
    },
    problem(unsupported,noFfmpeg){
      const item=find(current);
      if(!item) return;
      if(unsupported) {
        item.failed=true;
        post('failed/'+item.id);
        render();
        const next=beside(1);
        if(next) { choose(next,true); return; }
      }
      sayProblem(unsupported,noFfmpeg);
    },
  };
})();

)HTML");
}

QString controlsScript() {
  return QStringLiteral(R"HTML(// --- the controls -----------------------------------------------------------
(function(){
  const container=$('media-container'), ctrl=$('media-controls-bar');
  const btnPlay=$('c-play-btn'), volGroup=$('c-vol-group'), volBar=$('c-vol-bar'), timeline=$('c-timeline');
  let lastVolume=1, isDraggingVol=false, isOverControls=false, seeking=false, idleTimer=null;

  function updatePlayBtn(){
    $('c-ico-play').style.display=m.paused?'block':'none';
    $('c-ico-pause').style.display=m.paused?'none':'block';
    btnPlay.title=m.paused?T.play:T.pause;
    btnPlay.setAttribute('aria-label',btnPlay.title);
  }
  function togglePlay(){
    if(m.paused) m.play().catch(()=>{});
    else m.pause();
  }
  btnPlay.addEventListener('click',togglePlay);
  m.addEventListener('play',()=>{ updatePlayBtn(); resetIdle(); });
  m.addEventListener('pause',()=>{ updatePlayBtn(); resetIdle(); });
  m.addEventListener('click',togglePlay);
  const skip=by=>{ m.currentTime=Math.max(0,Math.min(m.duration||0,m.currentTime+by)); };
  $('c-rewind-btn').addEventListener('click',()=>skip(-15));
  $('c-forward-btn').addEventListener('click',()=>skip(15));

  function updateVolUi(){
    const off=m.muted||m.volume===0, v=off?0:m.volume, pct=(v*100)+'%';
    $('c-vol-ico-high').style.display=off?'none':'block';
    $('c-vol-ico-mute').style.display=off?'block':'none';
    $('c-vol-prog').style.width=pct;
    $('c-vol-thumb').style.left=pct;
    volBar.setAttribute('aria-valuenow',v.toFixed(2));
    volBar.title=Math.round(v*100)+'%';
    $('c-vol-btn').title=off?T.unmute:T.mute;
    $('c-vol-btn').setAttribute('aria-label',$('c-vol-btn').title);
  }
  function setVolume(value){
    m.volume=Math.max(0,Math.min(1,Math.round(value*100)/100));
    m.muted=m.volume===0;
    if(m.volume>0) lastVolume=m.volume;
    resetIdle();
  }
  function setVolumeFromEvent(e){
    const rect=$('c-vol-track').getBoundingClientRect();
    if(rect.width>0) setVolume((e.clientX-rect.left)/rect.width);
  }
  function toggleMute(){
    if(m.muted || m.volume===0) { m.muted=false; if(m.volume===0) m.volume=lastVolume; }
    else { lastVolume=m.volume; m.muted=true; }
    resetIdle();
  }
  $('c-vol-btn').addEventListener('click',toggleMute);
  volBar.addEventListener('mousedown',e=>{ isDraggingVol=true; volGroup.classList.add('active'); setVolumeFromEvent(e); });
  volBar.addEventListener('keydown',e=>{
    const by={ArrowRight:0.05,ArrowUp:0.05,ArrowLeft:-0.05,ArrowDown:-0.05}[e.key];
    if(!by) return;
    e.preventDefault(); e.stopPropagation();
    setVolume(m.volume+by);
  });
  volGroup.addEventListener('wheel',e=>{ e.preventDefault(); setVolume(m.volume+(e.deltaY<0?0.05:-0.05)); },{passive:false});
  m.addEventListener('volumechange',updateVolUi);

  const speeds=$('speed-menu'), speedMenu=menuOf($('c-gear-btn'),speeds);
  for(const speed of [0.5,0.75,1,1.25,1.5,2]) {
    const item=document.createElement('button');
    item.type='button'; item.textContent=speed+'x'; item.setAttribute('role','menuitemradio'); item.dataset.speed=speed;
    item.addEventListener('click',()=>{ m.playbackRate=speed; speedMenu.close(); });
    speeds.append(item);
  }
  const markSpeed=()=>{ for(const item of speeds.children) item.setAttribute('aria-checked',String(Number(item.dataset.speed)===m.playbackRate)); };
  m.addEventListener('ratechange',markSpeed);

  function updateProgress(){
    const cur=m.currentTime||0, dur=isFinite(m.duration)?m.duration:0;
    $('c-time-cur').textContent=fmtTime(cur);
    $('c-time-dur').textContent=fmtTime(dur);
    const pct=(dur>0?Math.min(1,cur/dur)*100:0)+'%';
    $('c-timeline-prog').style.width=pct;
    $('c-timeline-thumb').style.left=pct;
    $('c-timeline-buf').style.width=(dur>0 && m.buffered.length>0?m.buffered.end(m.buffered.length-1)/dur*100:0)+'%';
  }
  for(const event of ['timeupdate','loadedmetadata','progress','emptied']) m.addEventListener(event,updateProgress);
  function seekTo(e){
    const rect=timeline.getBoundingClientRect();
    if(m.duration>0 && rect.width>0) { m.currentTime=Math.max(0,Math.min(1,(e.clientX-rect.left)/rect.width))*m.duration; updateProgress(); }
  }
  timeline.addEventListener('mousedown',e=>{ seeking=true; seekTo(e); });
  addEventListener('mousemove',e=>{
    if(isDraggingVol) setVolumeFromEvent(e);
    if(seeking) seekTo(e);
    resetIdle();
  });
  addEventListener('mouseup',()=>{ isDraggingVol=seeking=false; volGroup.classList.remove('active'); });

  function toggleFs(){
    if(isVideo()) window.__daliniraEmbeddedFullscreen(document.documentElement.classList.contains('embedded-fullscreen')?'off':'on');
  }
  $('c-fs-btn').addEventListener('click',toggleFs);
  container.addEventListener('dblclick',e=>{ if(e.target===m || e.target===container) toggleFs(); });
  document.addEventListener('fullscreenchange',()=>{
    const on=document.documentElement.classList.contains('embedded-fullscreen');
    $('c-ico-fs-enter').style.display=on?'none':'block';
    $('c-ico-fs-exit').style.display=on?'block':'none';
    resetIdle();
  });

  ctrl.addEventListener('mouseenter',()=>{ isOverControls=true; resetIdle(); });
  ctrl.addEventListener('mouseleave',()=>{ isOverControls=false; resetIdle(); });
  // Over a video the controls go away while it plays.
  function resetIdle(){
    ctrl.classList.remove('idle');
    container.classList.remove('idle-cursor');
    clearTimeout(idleTimer);
    if(!isVideo() || m.paused || isOverControls || isDraggingVol || seeking || speedMenu.open) return;
    idleTimer=setTimeout(()=>{ if(isVideo() && !m.paused && !speedMenu.open) { ctrl.classList.add('idle'); container.classList.add('idle-cursor'); } },2500);
  }
  addEventListener('mousedown',resetIdle,{passive:true});

  addEventListener('keydown',ev=>{
    if(ev.target.tagName==='BUTTON' || ev.ctrlKey || ev.altKey || ev.metaKey || !engine.base || list.library) return;
    const key=ev.key.length===1?ev.key.toLowerCase():ev.key;
    const action={' ':togglePlay, f:toggleFs, m:toggleMute, j:()=>skip(-15), l:()=>skip(15), ArrowLeft:()=>skip(-5), ArrowRight:()=>skip(5),
                  ArrowUp:()=>setVolume(m.volume+0.05), ArrowDown:()=>setVolume(m.volume-0.05)}[key];
    if(!action) return;
    ev.preventDefault();
    action();
    resetIdle();
  });
  updatePlayBtn(); updateVolUi(); updateProgress(); markSpeed();
})();

)HTML");
}

QString barsScript() {
  return QStringLiteral(R"HTML(// --- live bars, songs only --------------------------------------------------
// With sound effects on they mirror the equalizer's bars: the browser works out
// the heights from the sound as it is played and sends each picture ("bars/live").
// Without effects there is no such sound: then the levels come from the file,
// decoded once more beside the player ("levels"), and move here the same way.
// Nothing here connects to the playing element. Styles and colours are those
// of the equalizer's bars (AudioSpectrumWidget).
const bars=(()=>{
  const canvas=$('bars'), button=$('c-bars-btn'), menu=$('bars-menu');
  const pen=canvas.getContext('2d',{alpha:false});
  const GROUND='#0d1319';
  let look=null, song=false, usable=false, parts=[], pending=null, retryAt=0;
  let timer=0, frame=0, last=0, turn=0, loudest=-18;
  let levels, peaks, holds, decibels;
  let stream=null, newest=null, streamAt=0;
  let clockTime=-1, clockAt=0, resting=true;

  const shown=()=>song && usable && look.shown;
  const active=()=>shown() && !document.hidden && !document.body.classList.contains('library');
  const silent=()=>m.paused || m.ended || m.muted || m.volume===0;
  // The time that is heard now. currentTime moves in small jumps; standing
  // still for longer means that nothing plays.
  function heard(now){
    if(silent()) { clockTime=-1; return -1; }
    const time=m.currentTime;
    if(time!==clockTime) { clockTime=time; clockAt=now; }
    const since=now-clockAt;
    return since>250 ? -1 : time+since/1000*m.playbackRate;
  }
  // Nothing plays or nothing is seen: no timer, no request, and no memory for
  // levels or the picture. One dot in the page's colour is left.
  function stop(){
    clearTimeout(timer); cancelAnimationFrame(frame); timer=frame=0;
    if(pending) { pending.controller.abort(); pending=null; }
    if(stream) { stream.abort(); stream=newest=null; }
    parts=[]; levels=peaks=holds=decibels=null; resting=true;
    if(canvas.width!==1 || canvas.height!==1) { canvas.width=canvas.height=1; pen.fillStyle=GROUND; pen.fillRect(0,0,1,1); }
  }
  // One picture after the other as it arrives; only the newest one counts.
  async function listen(){
    const own=stream=new AbortController(), size=4*look.bars;
    try {
      const answer=await fetch('bars/live',{cache:'no-store',signal:own.signal});
      if(!answer.ok) throw new Error('no live sound');
      const reader=answer.body.getReader();
      for(let rest=new Uint8Array(0);;) {
        const {done,value}=await reader.read();
        if(done || stream!==own) break;
        const all=new Uint8Array(rest.length+value.length), whole=all.length-all.length%size;
        all.set(rest); all.set(value,rest.length);
        rest=all.slice(whole);
        if(!whole) continue;
        newest=new DataView(all.buffer,whole-size,size);
        // Drawn with the screen's next picture.
        if(timer) { clearTimeout(timer); timer=0; frame=requestAnimationFrame(picture); }
      }
    } catch(_) {}
    if(stream!==own) return;
    // The effects were switched off.
    stream=newest=null; streamAt=performance.now()+1000;
    refresh();
  }
  async function load(from){
    const request=pending={from, controller:new AbortController()};
    try {
      const answer=await fetch(engine.base+'levels?t='+from.toFixed(3),{cache:'no-store',signal:request.controller.signal});
      if(!answer.ok) throw new Error('no levels');
      const data=new DataView(await answer.arrayBuffer());
      if(pending!==request) return;
      const pictures=Math.floor(data.byteLength/2/look.bars), whole=look.seconds*look.perSecond;
      parts.push({from, data, pictures, last:pictures<whole, to:from+pictures/look.perSecond});
      if(parts.length>3) parts.shift();
    } catch(_) { if(pending===request) retryAt=performance.now()+2000; }
    finally { if(pending===request) pending=null; }
  }
  // Fills `into` with the decibels at `time`; false when there are none.
  function read(time,into,now){
    const part=parts.find(p=>time>=p.from && (time<p.to || p.last));
    // (From a little earlier: the shown time may still step back.)
    const want=!part ? Math.max(0,time-1) : !part.last && part.to-time<6*m.playbackRate && !parts.some(p=>p.from<=part.to && (p.to>part.to || p.last && p!==part)) ? part.to : -1;
    if(want>=0 && now>=retryAt) {
      if(pending && !(time>=pending.from-0.01 && time<pending.from+look.seconds || want===pending.from)) { pending.controller.abort(); pending=null; }
      if(!pending) load(want);
    }
    if(!part || time>=part.to) return false;
    const at=Math.floor((time-part.from)*look.perSecond)*look.bars;
    for(let i=0;i<look.bars;++i) into[i]=part.data.getInt16(2*(at+i),true)/100;
    return true;
  }
  function step(now,seconds){
    if(!levels) [levels,peaks,holds,decibels]=Array.from({length:4},()=>new Float32Array(look.bars));
    if(look.live && !silent()) {
      if(!stream && now>=streamAt) listen();
      resting=false;
      if(!newest) return false;
      for(let i=0;i<look.bars;++i) {
        levels[i]=newest.getUint16(2*i,true)/65535;
        peaks[i]=newest.getUint16(2*(look.bars+i),true)/65535;
        holds[i]=0;
      }
      newest=null;
      return true;
    }
    const time=heard(now), some=time>=0 && !look.live && read(time,decibels,now);
    resting=true;
    if(some) {
      let top=-50;
      for(let i=0;i<look.bars;++i) { decibels[i]+=15*i/look.bars; if(decibels[i]>top) top=decibels[i]; }
      loudest+=(top-loudest)*(1-Math.exp(-seconds/(top>loudest?0.08:0.8)));
    }
    const rise=1-Math.exp(-seconds/0.012), fall=1-Math.exp(-seconds/0.1);
    for(let i=0;i<look.bars;++i) {
      const target=some ? Math.min(1,0.94*Math.pow(10,(decibels[i]-loudest)*0.45/20)) : 0;
      let level=levels[i]+(target-levels[i])*(target>levels[i]?rise:fall);
      if(level<0.004) level=0;
      if(level>=peaks[i]) { peaks[i]=level; holds[i]=0.2; }
      else { holds[i]-=seconds; if(holds[i]<0) peaks[i]=Math.max(level,peaks[i]+4*holds[i]*seconds); }
      levels[i]=level;
      if(level>0 || peaks[i]>0) resting=false;
    }
    return true;
  }
  const strongest=(values,from,to)=>{ let best=0; for(let i=from;i<to;++i) if(values[i]>best) best=values[i]; return best; };
  function draw(){
    const scale=window.devicePixelRatio||1;
    const width=Math.round(canvas.clientWidth*scale), height=Math.round(canvas.clientHeight*scale);
    if(width<20 || height<12) return;
    if(canvas.width!==width || canvas.height!==height) { canvas.width=width; canvas.height=height; }
    pen.fillStyle=GROUND; pen.fillRect(0,0,width,height);
    const gap=Math.max(1,Math.round(2*scale)), line=gap, style=look.style, rainbow=look.palette==='rainbow';
    const least=gap+Math.max(2,Math.round(4*scale));
    // Plain rectangles: much cheaper than one path of all bars.
    if(!rainbow) {
      const colours=pen.createLinearGradient(0,height,0,0);
      for(const [at,colour] of look.stops)
        if(style==='turbine') { colours.addColorStop(0.5+at/2,colour); colours.addColorStop(0.5-at/2,colour); }
        else colours.addColorStop(at,colour);
      pen.fillStyle=colours;
    }
    const own=along=>{ if(rainbow) pen.fillStyle='hsl('+360*((turn+along)%1)+',100%,57.5%)'; };
    const opposite=along=>{ if(rainbow) pen.fillStyle='hsl('+360*((turn+along+0.5)%1)+',100%,80%)'; };
    const bar=(x,w,level,peak,along)=>{
      const h=Math.round(height*level);
      if(h>0) { own(along); pen.fillRect(x,height-h,w,h); }
      if(peak>0) { opposite(along); pen.fillRect(x,Math.max(0,Math.round(height-height*peak-1.5*line)),w,line); }
    };
    if(style==='center') {
      const higher=look.bars-look.bass, slot=Math.max(least,width/2/higher);
      let middle=Math.round(slot-gap);
      if((width-middle)%2) ++middle;
      const side=(width-middle)/2, count=Math.min(higher,Math.floor(side/slot));
      bar(side,middle,strongest(levels,0,look.bass),strongest(peaks,0,look.bass),(look.bass-1)/look.bars);
      for(let i=0;i<count;++i) {
        const from=look.bass+Math.floor(i*higher/count), to=look.bass+Math.floor((i+1)*higher/count);
        const level=strongest(levels,from,to), peak=strongest(peaks,from,to);
        const inner=Math.floor(i*side/count)+gap, outer=Math.floor((i+1)*side/count);
        bar(side-outer,outer-inner,level,peak,from/look.bars);
        bar(side+middle+inner,outer-inner,level,peak,from/look.bars);
      }
      return;
    }
    const count=Math.min(look.bars,Math.floor(width/least));
    const block=Math.max(3,Math.round(6*scale)), blocks=Math.floor(height/block), centre=Math.round(height/2), half=centre-line;
    for(let i=0;i<count;++i) {
      const from=Math.floor(i*look.bars/count), to=Math.floor((i+1)*look.bars/count), along=i/count;
      const level=strongest(levels,from,to), peak=strongest(peaks,from,to);
      const x=Math.floor(i*width/count), w=Math.floor((i+1)*width/count)-gap-x;
      if(style==='led') {
        const lit=Math.round(blocks*level);
        own(along);
        // Unlit blocks: a tenth of the colour.
        pen.globalAlpha=0.1; pen.fillRect(x,height-blocks*block,w,(blocks-lit)*block); pen.globalAlpha=1;
        if(lit>0) pen.fillRect(x,height-lit*block,w,lit*block);
      } else if(style==='turbine') {
        // At least a dash, so the middle line stays visible where it is quiet.
        const h=Math.max(1,Math.round(half*level));
        own(along); pen.fillRect(x,centre-h,w,2*h);
        if(peak>0) { const p=Math.max(h,Math.round(half*peak)); opposite(along); pen.fillRect(x,centre-p-line,w,line); pen.fillRect(x,centre+p,w,line); }
      } else bar(x,w,level,peak,along);
    }
    if(style==='led') { pen.fillStyle=GROUND; for(let i=1;i<=blocks;++i) pen.fillRect(0,height-i*block,width,gap); }
  }
  // (With live sound the next picture's arrival ends the wait.)
  // look.frameMs and then the next picture of the screen: about 30 a second, half while saving power.
  function next(){ timer=setTimeout(()=>{ timer=0; frame=requestAnimationFrame(picture); },stream?150:look.frameMs||28); }
  function picture(now){
    frame=0;
    if(!active()) return;
    const seconds=Math.min(0.1,Math.max(0,(now-last)/1000)); last=now;
    turn=(turn+seconds*0.1)%1;
    if(step(now,seconds)) draw();
    // At rest nothing is drawn or read until something plays again.
    if(!resting || heard(now)>=0) next(); else stop();
  }
  function wake(){
    if(!active() || timer || frame) return;
    last=performance.now();
    if(resting && heard(last)<0) return;
    frame=requestAnimationFrame(picture);
  }
  function apply(){
    if(!look) return;
    button.hidden=!song || !usable;
    document.body.classList.toggle('bars-on',shown());
    list.place();
    button.classList.toggle('active',look.shown);
    for(const item of menu.querySelectorAll('[data-choice]')) {
      const [kind,id]=item.dataset.choice.split('/');
      item.setAttribute('aria-checked',String(kind==='shown' ? look.shown : look[kind]===id));
    }
    if(active()) wake(); else stop();
  }
  const barsMenu=menuOf(button,menu);
  function choose(change,path){
    Object.assign(look,change);
    apply();
    post('bars/'+path).catch(()=>{});
  }
  function build(){
    const entry=(name,choice,role,act)=>{
      const item=document.createElement('button');
      item.type='button'; item.setAttribute('role',role); item.dataset.choice=choice; item.append(name);
      item.addEventListener('click',act);
      return item;
    };
    const heading=document.createElement('div');
    heading.className='heading'; heading.textContent=T.bars_style;
    menu.replaceChildren(entry(T.bars_toggle,'shown','menuitemcheckbox',()=>choose({shown:!look.shown},look.shown?'off':'on')),heading,
      ...look.styles.map(style=>entry(style.name,'style/'+style.id,'menuitemradio',()=>choose({style:style.id,shown:true},'style/'+style.id))));
  }
  // Asked for with every song, and when the browser says that something changed.
  async function refresh(){
    if(!song) return;
    const base=engine.base;
    try {
      const state=await (await fetch('bars',{cache:'no-store'})).json();
      if(!song || base!==engine.base || !state.styles) return;
      usable=state.available;
      const first=!look;
      if(first || !barsMenu.open) look=state;
      else Object.assign(look,{live:state.live,palette:state.palette,stops:state.stops});
      if(!look.live && stream) { stream.abort(); stream=newest=null; }
      if(first) build();
      apply();
    } catch(_) {}
  }
  document.addEventListener('visibilitychange',()=>{ if(document.hidden) stop(); else refresh(); });
  for(const event of ['playing','timeupdate','volumechange','seeked']) m.addEventListener(event,wake);
  return {
    apply, refresh,
    // Between two files: at rest, but the place stays, so that nothing jumps.
    leave(){ stop(); usable=false; },
    // Another file: true for a song.
    file(isSong){
      stop();
      song=isSong; usable=false;
      if(!isSong) { barsMenu.close(); apply(); return; }
      refresh();
    },
  };
})();

list.start();
)HTML");
}

// The texts the script shows, as data.
QString texts() {
  static const std::pair<const char *, const char *> kTexts[] = {
      {"list", "media_player.list"},
      {"remove", "media_player.remove"},
      {"cannot_open", "media_player.cannot_open"},
      {"play", "media_player.play"},
      {"pause", "media_player.pause"},
      {"mute", "media_player.mute"},
      {"unmute", "media_player.unmute"},
      {"add_to_list", "media_player.add_to_list"},
      {"no_downloads", "media_player.no_downloads"},
      {"audio_title", "media_player.audio_title"},
      {"video_title", "media_player.video_title"},
      {"unsupported", "media_player.unsupported_codec"},
      {"needs_ffmpeg", "media_player.needs_ffmpeg"},
      {"bars_toggle", "audio.spectrum_toggle"},
      {"bars_style", "audio.spectrum_style"},
  };
  QJsonObject all;
  for (const auto &[name, key] : kTexts) all.insert(QLatin1String(name), I18n::text(QString::fromLatin1(key)));
  return QString::fromUtf8(QJsonDocument(all).toJson(QJsonDocument::Compact)).replace(QLatin1Char('<'), QLatin1String("\\u003c"));
}

}  // namespace

QString LocalMediaPlayerPage::html() {
  const QString page = I18n::localizeHtml(documentStart() + documentBody());
  return page + playerScript().replace(QLatin1String("@@TEXTS@@"), texts()) + controlsScript() + barsScript() +
         QStringLiteral(R"HTML(
</script></body></html>
)HTML");
}
