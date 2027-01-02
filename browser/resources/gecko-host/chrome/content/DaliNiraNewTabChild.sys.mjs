export class DaliNiraNewTabChild extends JSWindowActorChild {
 async handleEvent(e){
  const d=this.document;
  if(e.type==='DOMContentLoaded'||e.type==='pageshow'){
   if(e.originalTarget!==d||d.documentURI!=='about:dalinira-newtab')return;
   const payload=await this.sendQuery('NewTab:Ready',{});
   if(!payload?.ok||this.document!==d||d.defaultView.document!==d)return;
   const parsed=new d.defaultView.DOMParser().parseFromString(payload.markup,'text/html');
   // This transport contains markup only; no executable or frame content.
   if(parsed.querySelector('script,iframe,object,embed,base,meta[http-equiv]'))throw Error('invalid markup');
   for(const el of parsed.querySelectorAll('*'))for(const attr of el.attributes)if(attr.name.toLowerCase().startsWith('on'))throw Error('event attribute');
   if(!(e.type==='pageshow'&&e.persisted))d.replaceChild(d.importNode(parsed.documentElement,true),d.documentElement);
   this.editItem=null;this.editIndex=-1;this.menuWidget=null;this.dragFrom=-1;this.dragStartX=0;this.dragStartY=0;this.dragMoved=false;this.dragSlots=null;this.dragOrigCenter=null;this.dragSuppressUntil=0;this.widgetOrder='downloads,bookmarks,recent,sleeping,media';this.sequence=0;this.suggestId=0;this.rows=null;this.rowsId=0;this.removing=false;this.activation=payload.activation;this.instance=payload.instance;this.revision=payload.state.revision;
   if(typeof payload.draft==='string')d.getElementById('query').value=payload.draft;
   this.state(payload.state);
   if(payload.ui?.open===true)d.dispatchEvent(new d.defaultView.CustomEvent('DngNewTabRestoreUi',{detail:Cu.cloneInto(payload.ui,d.defaultView)}));
   await this.sendQuery('NewTab:Presented',{instance:this.instance});return;
  }
  // Gecko never counts contextmenu as user input (UserActivation::IsUserInteractionEvent):
  // it only records which card the menu is for and sends nothing; the menu
  // item's own click is user input and carries the action.
  const passivePointer=e.type==='pointermove'||e.type==='pointercancel'||e.type==='contextmenu';
  if(!this.instance||!e.isTrusted||(e.originalTarget!==d&&e.originalTarget?.ownerDocument!==d)||d.defaultView.document!==d||
    this.browsingContext!==this.browsingContext.top||(!passivePointer&&!d.defaultView.windowUtils.isHandlingUserInput))return;
  const rawT=e.originalTarget,t=rawT===d?d.documentElement:(rawT?.nodeType===1?rawT:rawT?.parentElement);
  if(!t)return;
  const b=t.closest?.('button,[data-dng-item]');let action=null;
  if(e.type==='pointerdown'&&e.button===1){
   if(b?.dataset.dngItem||(b?.dataset.dngWidget&&b?.dataset.dngWidgetItem))e.preventDefault();
   return;
  }
  if(e.type==='pointerdown'&&e.button===0){
   if(e.ctrlKey||e.metaKey||e.shiftKey)return;
   const w=t.closest?.('.shortcut-wrap[data-dng-reorderable="true"]');
   if(w&&!t.closest?.('.shortcut-more')){
    const wraps=[...d.querySelectorAll('.shortcut-wrap[data-dng-reorderable="true"]')];
    this.dragSlots=wraps.map(el=>{const r=el.getBoundingClientRect();return {index:Number(el.dataset.dngIndex),cx:r.left+r.width/2,cy:r.top+r.height/2};});
    const wr=w.getBoundingClientRect();
    this.dragOrigCenter={x:wr.left+wr.width/2,y:wr.top+wr.height/2};
    this.dragFrom=Number(w.dataset.dngIndex);this.dragStartX=e.clientX;this.dragStartY=e.clientY;this.dragMoved=false;
   }
   return;
  }
  if(e.type==='pointermove'){
   if(this.dragFrom>=0&&!this.dragMoved&&Math.hypot(e.clientX-this.dragStartX,e.clientY-this.dragStartY)>6){
    this.dragMoved=true;
   }
   return;
  }
  if(e.type==='pointercancel'){this.dragFrom=-1;this.dragMoved=false;this.dragSlots=null;this.dragOrigCenter=null;return;}
  if(e.type==='pointerup'){
   if(this.dragFrom<0)return;
   const from=this.dragFrom,moved=this.dragMoved,slots=this.dragSlots,orig=this.dragOrigCenter;
   this.dragFrom=-1;this.dragMoved=false;this.dragSlots=null;this.dragOrigCenter=null;
   if(!moved||!slots||!slots.length||!orig)return;
   this.dragSuppressUntil=Date.now()+450;
   const curX=orig.x+(e.clientX-this.dragStartX),curY=orig.y+(e.clientY-this.dragStartY);
   let to=from,bestDist=Infinity;
   for(const slot of slots){
    const dist=Math.hypot(curX-slot.cx,curY-slot.cy);
    if(dist<bestDist){bestDist=dist;to=slot.index;}
   }
   if(Number.isInteger(to)&&to>=0&&to!==from){
    action={kind:'shortcut-reorder',fromIndex:from,toIndex:to};
   }
  }
  if(t.id==='np-seek'&&!t.disabled){
   if(e.type==='change')this.seekMedia(d,t,0);
   // Five seconds, as in players; the page follows.
   if(e.type==='keydown'&&/^Arrow(Left|Right|Up|Down)$/.test(e.key)&&!e.ctrlKey&&!e.altKey&&!e.metaKey&&!e.shiftKey){
    e.preventDefault();
    t.value=Number(t.value)+(/Left|Down/.test(e.key)?-5:5);
    t.dispatchEvent(new d.defaultView.CustomEvent('DngSeekKey'));
    this.seekMedia(d,t,150);
   }
   return;
  }
  if(e.type==='keydown'&&e.key==='Enter'&&t.id==='query'){e.preventDefault();const row=this.chosenRow(d,t);action=row>=0?{kind:'suggestion',id:this.rowsId,index:row}:{kind:'search',query:t.value};this.invalidateSuggestions();}
  if(e.type==='keydown'&&e.key==='Escape'&&t.id==='query')this.invalidateSuggestions();
  const shortcut=()=>{const name=d.getElementById('shortcut-name').value,url=d.getElementById('shortcut-url').value.includes('://')?d.getElementById('shortcut-url').value:'https://'+d.getElementById('shortcut-url').value;return this.editItem?{kind:'shortcut-edit',itemId:this.editItem,name,url}:{kind:'shortcut-add',name,url};};
  if(e.type==='keydown'&&e.key==='Enter'&&['shortcut-name','shortcut-url'].includes(t.id)&&!d.getElementById('shortcut-save').disabled){e.preventDefault();action=shortcut();}
  if(e.type==='contextmenu'){
   if(t.closest?.('input,textarea'))return;
   const wrap=t.closest?.('.shortcut-wrap[data-dng-item-id]');
   if(wrap){this.editItem=wrap.dataset.dngItemId;this.editIndex=Number(wrap.dataset.dngIndex??-1);this.menuWidget=null;return;}
   const wb=t.closest?.('[data-dng-widget][data-dng-widget-item]');
   if(wb){this.editItem=wb.dataset.dngWidgetItem;this.editIndex=-1;this.menuWidget=wb.dataset.dngWidget;return;}
   return;
  }
  if(e.type==='auxclick'&&e.button===1&&!e.altKey){
   if(b?.dataset.dngItem)action={kind:'speed-dial',itemId:b.dataset.dngItem,openIn:e.shiftKey?'new-tab-active':'new-tab'};
   else if(b?.dataset.dngWidget&&b?.dataset.dngWidgetItem)action={kind:'widget-open',widget:b.dataset.dngWidget,itemId:b.dataset.dngWidgetItem,openIn:e.shiftKey?'new-tab-active':'new-tab'};
  }
  if(e.type==='click'&&e.button===0){
   if(b?.dataset.dngMedia){
    e.preventDefault();
    const source=b.dataset.dngMediaSource||d.getElementById('media-card')?.dataset.source||'';
    if(!b.disabled&&source)this.sendQuery('NewTab:MediaAction',{instance:this.instance,activation:this.activation,op:b.dataset.dngMedia,source}).catch(()=>{});
    return;
   }
   if(b?.dataset.dngMore){this.editItem=b.dataset.dngMore;this.editIndex=Number(b.dataset.dngIndex??-1);this.menuWidget=null;}
   if(b?.dataset.dngAdd){this.editItem=null;this.editIndex=-1;this.menuWidget=null;}
   if(b?.id==='shortcut-save'&&!b.disabled)action=shortcut();
   const openMenuMap={'shortcut-menu-open-tab':'new-tab','shortcut-menu-open-split':'split-tab','shortcut-menu-open-window':'new-window','shortcut-menu-open-incognito':'private-window','shortcut-menu-copy-link':'copy-link'};
   if(b&&openMenuMap[b.id]&&this.editItem){
    action=this.menuWidget?{kind:'widget-open',widget:this.menuWidget,itemId:this.editItem,openIn:openMenuMap[b.id]}:{kind:'speed-dial',itemId:this.editItem,openIn:openMenuMap[b.id]};
   }
   if(b?.id==='shortcut-menu-remove'&&this.editItem&&!this.menuWidget)action={kind:this.source==='custom'?'shortcut-remove':'site-remove',itemId:this.editItem};
   if(b?.id==='shortcut-menu-pin'&&this.editItem&&!this.menuWidget)action={kind:'shortcut-pin',itemId:this.editItem};
   if((b?.id==='shortcut-menu-scope-here'||b?.id==='shortcut-menu-scope-all')&&this.editItem&&!this.menuWidget)action={kind:'shortcut-scope',itemId:this.editItem,everywhere:b.id==='shortcut-menu-scope-all'};
   if(b?.id==='shortcut-menu-move-left'&&this.editIndex>0&&!this.menuWidget)action={kind:'shortcut-reorder',fromIndex:this.editIndex,toIndex:this.editIndex-1};
   if(b?.id==='shortcut-menu-move-right'&&this.editIndex>=0&&!this.menuWidget)action={kind:'shortcut-reorder',fromIndex:this.editIndex,toIndex:this.editIndex+1};
   if(b?.id==='restore-frequent-sites')action={kind:'sites-restore'};
   if(b?.id==='newtab-reset-defaults')action={kind:'reset-defaults'};
   if(b?.id==='newtab-open-home-settings')action={kind:'open-home-settings'};
   if((b?.id==='recent-widget-clear'||b?.id==='recent-widget-clear-drawer')&&!b.disabled)action={kind:'recent-clear'};
   if(b?.id==='background-upload'&&!b.disabled)action={kind:'background',op:'pick'};
   if(b?.id==='background-remove'&&!b.disabled)action={kind:'background',op:'remove'};
   if((b?.id==='gallery-upload'||b?.dataset.galleryUpload==='true')&&!b.disabled)action={kind:'background',op:'pick-gallery'};
   if(b?.dataset.galleryReplace&&!b.disabled)action={kind:'background',op:'replace-gallery',imageId:b.dataset.galleryReplace};
   if(b?.dataset.galleryRemove&&!b.disabled)action={kind:'background',op:'remove-gallery',imageId:b.dataset.galleryRemove};
   if(b?.dataset.wallpaperGlass==='true')action={kind:'visual',key:'sidePanelWallpaperGlass',value:true};
   if(b?.dataset.themeId)action={kind:'theme-select',themeId:b.dataset.themeId};
   if(b?.dataset.customThemeDelete)action={kind:'custom-theme-delete',themeId:b.dataset.customThemeDelete};
   if(b?.id==='custom-theme-save'){
    const name=(d.getElementById('custom-theme-name')?.value||'').trim();
    const id=(d.getElementById('custom-theme-id')?.value||'').trim();
    const val=elId=>d.getElementById(elId)?.value||'';
    if(name)action={kind:'custom-theme-save',id,name,accent:val('ct-accent'),accentSecondary:val('ct-accent2'),background:val('ct-bg'),text:val('ct-text'),card:val('ct-card'),border:val('ct-border'),gradientStart:val('ct-grad1'),gradientEnd:val('ct-grad2')};
   }
   if(t.name==='top-sites-source')action={kind:'source',value:t.value};
   if(t.name==='custom-engine')action={kind:'provider',value:t.value};
   if(b?.dataset.dngItem){
    if(Date.now()<this.dragSuppressUntil){e.preventDefault();return;}
    if((e.ctrlKey||e.metaKey)&&!e.altKey)action={kind:'speed-dial',itemId:b.dataset.dngItem,openIn:e.shiftKey?'new-tab-active':'new-tab'};
    else if(e.shiftKey&&!e.altKey)action={kind:'speed-dial',itemId:b.dataset.dngItem,openIn:'new-window'};
    else action={kind:'speed-dial',itemId:b.dataset.dngItem};
   }
   else if(b?.dataset.dngWidget&&b?.dataset.dngWidgetItem){
    if((e.ctrlKey||e.metaKey)&&!e.altKey)action={kind:'widget-open',widget:b.dataset.dngWidget,itemId:b.dataset.dngWidgetItem,openIn:e.shiftKey?'new-tab-active':'new-tab'};
    else if(e.shiftKey&&!e.altKey)action={kind:'widget-open',widget:b.dataset.dngWidget,itemId:b.dataset.dngWidgetItem,openIn:'new-window'};
    else action={kind:'widget-open',widget:b.dataset.dngWidget,itemId:b.dataset.dngWidgetItem};
   }
   else if(b?.dataset.widgetMove&&!b.disabled){
    const [wKey,dir]=b.dataset.widgetMove.split(':');const order=(this.widgetOrder||'downloads,bookmarks,recent,sleeping,media').split(',');const i=order.indexOf(wKey);const j=dir==='up'?i-1:i+1;
    if(i>=0&&j>=0&&j<order.length){[order[i],order[j]]=[order[j],order[i]];action={kind:'visual',key:'widgetOrder',value:order.join(',')};}
   }
   else if(b?.dataset.engine)action={kind:'provider',value:b.dataset.engine};
   else if(b?.dataset.appTheme)action={kind:'visual',key:'appTheme',value:b.dataset.appTheme};
   else if(b?.dataset.theme)action={kind:'visual',key:'theme',value:b.dataset.theme};
   else if(b?.dataset.backgroundFit)action={kind:'visual',key:'backgroundFit',value:b.dataset.backgroundFit};
   else if(b?.dataset.shortcutRows)action={kind:'visual',key:'shortcutRows',value:Number(b.dataset.shortcutRows)};
   else if(b?.dataset.clockFormat)action={kind:'visual',key:'clockFormat',value:b.dataset.clockFormat};
   else if(b?.dataset.widgetSize)action={kind:'visual',key:'widgetSize',value:b.dataset.widgetSize};
   else if(b?.dataset.widgetPosition)action={kind:'visual',key:'widgetPosition',value:b.dataset.widgetPosition};
   else if(b?.dataset.background&&(b.dataset.background!=='custom'||this.customBackground===true)&&(!b.dataset.background.startsWith('user-')||(this.galleryIds&&this.galleryIds.includes(b.dataset.background))))action={kind:'visual',key:'backgroundSource',value:b.dataset.background};
   else if(b?.dataset.clockStyle)action={kind:'visual',key:'clockStyle',value:b.dataset.clockStyle};
   else if(b?.dataset.clockPosition)action={kind:'visual',key:'clockPosition',value:b.dataset.clockPosition};
   const map={'background-toggle':'backgroundVisible','search-toggle':'searchVisible','clock-toggle':'clock','date-toggle':'date','shortcuts-toggle':'shortcuts','downloads-card-toggle':'showDownloadsCard','bookmarks-widget-toggle':'showBookmarksWidget','recent-widget-toggle':'showRecentWidget','sleeping-widget-toggle':'showSleepingWidget','media-widget-toggle':'showMediaWidget'};
   if(map[t.id])action={kind:'visual',key:map[t.id],value:t.checked};
   if(t.id==='suggestions-toggle'){action={kind:'suggestions',value:t.checked};this.invalidateSuggestions();}
   const pick=b?.dataset.dngSuggestion??b?.dataset.dngSuggestionRemove;
   if(pick!==undefined&&this.rows&&!this.removing){
    const index=Number(pick);
    if(Number.isInteger(index)&&index>=0&&index<this.rows.length){
     if(b.dataset.dngSuggestionRemove!==undefined){if(this.rows[index].removable===true){action={kind:'suggestion-remove',id:this.rowsId,index};this.removing=true;}}
     else{action={kind:'suggestion',id:this.rowsId,index};this.invalidateSuggestions();}
    }
   }
  }
  if(e.type==='change'&&t.id==='clock-format')action={kind:'visual',key:'clockFormat',value:t.value};
  if(e.type==='change'&&t.id==='background-fit')action={kind:'visual',key:'backgroundFit',value:t.value};
  if(e.type==='change'&&t.id==='shortcut-rows')action={kind:'visual',key:'shortcutRows',value:Number(t.value)};
  if(e.type==='change'&&t.id==='custom-bg-color'&&/^#[0-9a-fA-F]{6}$/.test(t.value))action={kind:'visual',key:'customColor',value:t.value};
  if(e.type==='input'&&t.id==='query'){this.sendAsyncMessage('NewTab:Draft',{draft:t.value});this.scheduleSuggestions(d,t.value);}
  if(e.type==='input'||e.type==='change'){
   // A drag's input events come from pointer moves (not user input): its change commits.
   const map={'dim':'dim','frequent-panel-opacity':'frequentPanelOpacity','frequent-icon-opacity':'frequentIconOpacity','sidepanel-glass-opacity':'sidePanelOpacity','sidepanel-glass-blur':'sidePanelBlur','media-card-opacity':'mediaCardOpacity','media-bars-opacity':'mediaBarsOpacity'};
   if(map[t.id])action={kind:'visual',key:map[t.id],value:Number(t.value)};
  }
  if(action){
   e.preventDefault();if(!Number.isSafeInteger(++this.sequence))return;const proposal={instance:this.instance,revision:this.revision,activation:this.activation,sequence:this.sequence,action};
   if(e.type==='input'&&action.kind==='visual'){
    if(this.sliderTimer)d.defaultView.clearTimeout(this.sliderTimer);
    this.sliderTimer=d.defaultView.setTimeout(()=>{try{if(this.document===d&&d.defaultView.document===d&&this.revision===proposal.revision&&this.activation===proposal.activation)this.sendQuery('NewTab:Action',proposal);}catch(e){}},100);
   }else this.sendQuery('NewTab:Action',proposal);
  }
 }
 // Where the user put the card's slider; a key held down sends its last place.
 seekMedia(d,slider,wait){
  const source=d.getElementById('media-card')?.dataset.source,position=Number(slider.value),instance=this.instance,activation=this.activation;
  if(this.seekTimer)d.defaultView.clearTimeout(this.seekTimer);
  this.seekTimer=d.defaultView.setTimeout(()=>{
   this.seekTimer=0;
   if(source&&Number.isFinite(position)&&this.document===d&&this.instance===instance)this.sendQuery('NewTab:MediaAction',{instance,activation,op:'seek',source,position}).catch(()=>{});
  },wait);
 }
 // Suggestions: only for the focused search field, only while they are on,
 // at most one request per 80 ms of typing; a newer request voids older rows.
 invalidateSuggestions(){++this.suggestId;this.rows=null;this.removing=false;if(this.suggestTimer)this.document?.defaultView?.clearTimeout(this.suggestTimer);this.suggestTimer=0;}
 scheduleSuggestions(d,value){
  this.invalidateSuggestions();
  if(this.suggestionsOn!==true||!value.trim()||value.length>256)return;
  const id=this.suggestId;
  this.suggestTimer=d.defaultView.setTimeout(()=>{
   this.suggestTimer=0;
   try{const q=d.getElementById('query');
    if(this.document!==d||d.defaultView.document!==d||id!==this.suggestId||this.suggestionsOn!==true||d.activeElement!==q||q.value!==value)return;
    this.sendQuery('NewTab:Suggest',{instance:this.instance,activation:this.activation,revision:this.revision,id,query:value}).catch(()=>{});
   }catch(e){}
  },80);
 }
 // The row the user highlighted with the arrow keys (the page marks it).
 chosenRow(d,q){const list=d.getElementById('search-suggestions'),m=/^suggestion-(\d{1,2})$/.exec(q.getAttribute('aria-activedescendant')||'');if(!m||!list||list.hidden||!this.rows||this.removing)return -1;const index=Number(m[1]);return index<this.rows.length?index:-1;}
 state(state){const d=this.document;this.revision=state.revision;this.source=state.source;this.customBackground=state.background?.custom===true;this.galleryIds=Array.isArray(state.background?.gallery)?state.background.gallery.map(g=>g.id):[];this.suggestionsOn=state.suggestions===true;this.widgetOrder=state.visual?.widgetOrder||'downloads,bookmarks,recent,sleeping,media';if(!this.suggestionsOn)this.invalidateSuggestions();d.dispatchEvent(new d.defaultView.CustomEvent('DngNewTabState',{detail:Cu.cloneInto(state,d.defaultView)}));}
 receiveMessage(msg){
  const d=this.document;
  if(msg.name==='NewTab:Availability'){
   const ov=d.getElementById('customization-overlay');
   const open=!!(ov&&!ov.hidden);
   let panel='main',wpTab='',scrollTop=0;
   if(open){
    for(const p of d.querySelectorAll('[data-category-panel]'))if(!p.hidden&&p.dataset.categoryPanel){panel=p.dataset.categoryPanel;break;}
    wpTab=d.querySelector('[data-wp-tab].active')?.dataset?.wpTab||'';
    scrollTop=Math.max(0,Math.round(d.querySelector('.modal-content')?.scrollTop||0));
   }
   return {available:true,ui:{open,panel,wpTab,scrollTop}};
  }
  if(msg.name==='NewTab:Test'&&Services.env.get('DNG_TEST_INPUT')==='1'){
   const op=msg.data.operation,list=d.getElementById('search-suggestions'),toggle=d.getElementById('suggestions-toggle');
   if(op==='inspect-layout'){const w=d.defaultView,box=e=>{if(!e||e.hidden)return null;const r=e.getBoundingClientRect();return r.width&&r.height?{x:r.x,y:r.y,width:r.width,height:r.height}:null;};
    return {innerWidth:w.innerWidth,innerHeight:w.innerHeight,clientWidth:d.documentElement.clientWidth,scrollWidth:d.documentElement.scrollWidth,
     bodyScrollWidth:d.body?d.body.scrollWidth:0,clock:box(d.getElementById('clock-widget')),clockClass:d.getElementById('clock-widget')?.className||'',
     search:box(d.getElementById('search')),page:box(d.getElementById('page')),brand:box(d.querySelector('.brand'))};}
   if(op==='inspect-clock-matrix'){const w=d.getElementById('clock-widget'),win=d.defaultView;if(!w)return {rows:[]};const original=w.className,rows=[];
    const rect=e=>{if(!e||e.hidden)return null;const r=e.getBoundingClientRect();return r.width&&r.height?{x:r.x,y:r.y,width:r.width,height:r.height}:null;};
    const union=list=>{const rs=list.map(rect).filter(Boolean);if(!rs.length)return null;const x=Math.min(...rs.map(r=>r.x)),y=Math.min(...rs.map(r=>r.y));return {x,y,width:Math.max(...rs.map(r=>r.x+r.width))-x,height:Math.max(...rs.map(r=>r.y+r.height))-y,items:rs};};
    const parts=()=>{const row=d.getElementById('shortcut-list');const items=row&&!row.closest('[hidden]')?[...row.children]:[];return {search:rect(d.getElementById('search')),brand:rect(d.querySelector('.brand')),shortcuts:union(items)};};
    for(const style of ['classic','digital','minimal','wall','modern-analog','neon','flip'])for(const position of ['top-left','top-right','bottom-left','bottom-right']){
     w.className='clock-widget style-'+style+' position-'+position;w.style.removeProperty('--clock-scale');const corner=rect(w),cornerParts=parts();
     win.dispatchEvent(new win.Event('resize'));
     rows.push({style,position,corner,cornerParts,inline:w.classList.contains('clock-inline'),scale:Number(w.style.getPropertyValue('--clock-scale')||1),clock:rect(w),parts:parts(),scrollWidth:d.documentElement.scrollWidth});}
    w.className=original;w.style.removeProperty('--clock-scale');win.dispatchEvent(new win.Event('resize'));
    return {innerWidth:win.innerWidth,innerHeight:win.innerHeight,rows};}
   if(op==='inspect-parity')return {searchFocused:!!d.getElementById('page')?.classList.contains('search-focused'),
    shortcutIcons:[...d.querySelectorAll('#shortcut-list .shortcut-icon')].map(el=>{const img=el.querySelector('img');return img?{png:img.getAttribute('src')?.startsWith('data:image/png;base64,')===true,length:img.getAttribute('src')?.length||0}:{letter:el.textContent};}),
    suggestionsVisible:!!list&&!list.hidden,suggestionTexts:list?[...list.querySelectorAll('.suggestion-action span')].map(el=>el.textContent):[],
    suggestionIcons:list?[...list.querySelectorAll('.suggestion-action img')].filter(img=>img.getAttribute('src')?.startsWith('data:image/png;base64,')).length:0,
    removable:list?list.querySelectorAll('[data-dng-suggestion-remove]').length:0,activeDescendant:d.getElementById('query')?.getAttribute('aria-activedescendant')||'',
    toggle:toggle?{checked:toggle.checked,disabled:toggle.disabled}:null,queryValue:d.getElementById('query')?.value,focusedId:d.activeElement?.id||''};
   // Messages the page itself can never send (bypassing this actor's own checks):
   // the host must refuse them.
   if(op==='forge-suggest')return this.sendQuery('NewTab:Suggest',{instance:this.instance,activation:this.activation,revision:this.revision,id:this.suggestId+1000,query:'forged'}).then(r=>({ok:r?.ok===true}));
   if(['forge-suggestion-index','forge-toggle-string','forge-toggle-on'].includes(op))return this.sendQuery('NewTab:Action',{instance:this.instance,revision:this.revision,activation:this.activation,sequence:++this.sequence,action:op==='forge-toggle-string'?{kind:'suggestions',value:'true'}:op==='forge-toggle-on'?{kind:'suggestions',value:true}:{kind:'suggestion',id:this.rowsId||1,index:11}}).then(r=>({ok:r?.ok===true}));
   // Customization, Cards and card-menu facts and focus targets (tests only).
   if(op==='inspect-customize'){const q=id=>d.getElementById(id),root=d.defaultView.getComputedStyle(d.documentElement),menu=q('shortcut-menu'),more=d.querySelector('[data-dng-more]');
    return {cardsHidden:!!q('cards')?.hidden,downloadsCardHidden:!!q('downloads-card')?.hidden,downloadsToggle:!!q('downloads-card-toggle')?.checked,downloadsToggleDisabled:!!q('downloads-card-toggle')?.disabled,
     blockedCardHidden:!!q('protection-card')?.hidden,blockedMode:q('blocked-counter-mode')?.value||'',iconValue:q('frequent-icon-opacity')?.value||'',iconAlpha:root.getPropertyValue('--frequent-icon-alpha').trim(),honeycomb:d.defaultView.getComputedStyle(d.querySelector('.color-background-card'),'::before').clipPath.startsWith('polygon(')&&parseFloat(d.defaultView.getComputedStyle(d.querySelector('.color-background-card'),'::before').width)<=80&&d.defaultView.getComputedStyle(d.querySelector('.clock-card')).clipPath==='none',provider:q('engine')?.value||'',providerIcon:q('engine-current-icon')?.alt||'',providerPlaceholder:q('query')?.placeholder||'',providerRadio:d.querySelector('input[name="custom-engine"]:checked')?.value||'',downloadsValue:q('downloads-card-value')?.textContent||'',blockedValue:q('protection-card-value')?.textContent||'',panelValue:q('frequent-panel-opacity')?.value||'',panelAlpha:root.getPropertyValue('--frequent-panel-alpha').trim(),
     moreCount:d.querySelectorAll('[data-dng-more]').length,itemCount:d.querySelectorAll('[data-dng-item]').length,menuHidden:!!menu?.hidden,editHidden:!!q('shortcut-menu-edit')?.hidden,firstMoreExpanded:more?.getAttribute('aria-expanded')||'',firstMoreLabel:more?.getAttribute('aria-label')||'',
     focusedId:d.activeElement?.id||'',uploadDisabled:!!q('background-upload')?.disabled,customCardHidden:!!q('custom-background-card')?.hidden,status:q('background-status')?.textContent||'',
     customImage:(q('dng-custom-background')?.getAttribute('src')||'').startsWith('data:image/jpeg;base64,'),bodyCustom:(d.body.style.backgroundImage||'').startsWith('url("data:image/jpeg')};}
   const customizeTargets={'focus-provider-Google':'input[name="custom-engine"][value="Google"]','focus-provider-DuckDuckGo':'input[name="custom-engine"][value="DuckDuckGo"]','focus-provider-Startpage':'input[name="custom-engine"][value="Startpage"]','focus-provider-Mojeek':'input[name="custom-engine"][value="Mojeek"]','focus-cards-category':'[data-category="cards"]','focus-topsites-category':'[data-category="topsites"]','focus-background-category':'[data-category="background"]',
    'focus-blocked-card-toggle':'#blocked-card-toggle','focus-blocked-mode':'#blocked-counter-mode','focus-icon-slider':'#frequent-icon-opacity','focus-bookmarks-source':'input[name="top-sites-source"][value="bookmarks"]','focus-frequent-source':'input[name="top-sites-source"][value="frequent"]','focus-downloads-card-toggle':'#downloads-card-toggle','focus-panel-slider':'#frequent-panel-opacity','focus-first-more':'[data-dng-more]','focus-background-upload':'#background-upload','focus-restore-sites':'#restore-frequent-sites'};
   if(customizeTargets[op]){const el=d.querySelector(customizeTargets[op]);if(el){el.focus();return {focused:d.activeElement===el};}return {focused:false};}
   if(op==='focus-suggestions-category'){const b=d.querySelector('[data-category="search"]');if(b){b.focus();return {focused:d.activeElement===b};}return {focused:false};}
   if(op==='focus-suggestions-toggle'){if(toggle){toggle.focus();return {focused:d.activeElement===toggle};}return {focused:false};}
   if(op==='focus-first-suggestion-remove'){const b=list?.querySelector('[data-dng-suggestion-remove]');if(b){b.focus();return {focused:d.activeElement===b};}return {focused:false};}
   if(op==='ctrl-click-first-site'){
    const el=d.querySelector('[data-dng-item]');if(!el)return {clicked:false};
    const r=el.getBoundingClientRect(),win=d.defaultView,x=r.left+r.width/2,y=r.top+r.height/2;
    const mod=Ci.nsIDOMWindowUtils.MODIFIER_CONTROL;
    win.windowUtils.sendMouseEvent('mousedown',x,y,0,1,mod);
    win.windowUtils.sendMouseEvent('mouseup',x,y,0,1,mod);
    return {clicked:true};
   }
   if(op==='contextmenu-first-site'){
    const el=d.querySelector('.shortcut-wrap[data-dng-item-id] [data-dng-item]');if(!el)return {opened:false};
    const r=el.getBoundingClientRect(),win=d.defaultView,x=r.left+r.width/2,y=r.top+r.height/2;
    win.windowUtils.sendMouseEvent('contextmenu',x,y,2,1,0);
    const menu=d.getElementById('shortcut-menu');
    return {opened:!!menu&&!menu.hidden,focusedId:d.activeElement?.id||''};
   }
   if(msg.data.operation==='inspect')return {uri:d.documentURI,title:d.title,query:!!d.getElementById('query'),queryValue:d.getElementById('query')?.value,items:d.querySelectorAll('[data-dng-item]').length,images:d.querySelectorAll('img[src^="data:"]').length,system:d.nodePrincipal.isSystemPrincipal,content:d.nodePrincipal.isContentPrincipal,security:d.getElementById('dng-security-fixture')?.textContent||'',Services:typeof d.defaultView.wrappedJSObject.Services,actorInstance:this.instance,actorRevision:this.revision,actorActivation:this.activation};
   const target=msg.data.operation==='focus-last-more'?[...d.querySelectorAll('[data-dng-more]')].at(-1):msg.data.operation==='focus-shortcut-edit'?d.getElementById('shortcut-menu-edit'):msg.data.operation==='focus-shortcut-remove'?d.getElementById('shortcut-menu-remove'):msg.data.operation==='focus-shortcut-copy-link'?d.getElementById('shortcut-menu-copy-link'):msg.data.operation==='focus-search'?d.getElementById('query'):msg.data.operation==='focus-first-site'?d.querySelector('[data-dng-item]'):msg.data.operation==='focus-theme'?d.querySelector('[data-theme="flow"]'):msg.data.operation==='focus-customize'?d.getElementById('customize'):msg.data.operation==='focus-close-customize'?d.getElementById('customization-close'):msg.data.operation==='focus-add'?d.querySelector('[data-dng-add]'):msg.data.operation==='focus-shortcut-name'?d.getElementById('shortcut-name'):msg.data.operation==='focus-shortcut-url'?d.getElementById('shortcut-url'):msg.data.operation==='focus-shortcut-cancel'?d.getElementById('shortcut-cancel'):null;
   if(target){target.focus();return {focused:d.activeElement===target};}return {focused:false};
  }
  if(msg.name==='NewTab:Activation'&&this.instance===msg.data.instance){this.activation=msg.data.activation;return;}
  if(msg.name==='NewTab:Suggestions'&&this.instance===msg.data.instance&&d.documentURI==='about:dalinira-newtab'&&d.defaultView.document===d){
   // Only the answer to the latest request, for the text still in the field.
   const q=d.getElementById('query');
   if(msg.data.id!==this.suggestId||!q||q.value!==msg.data.query||d.activeElement!==q||this.suggestionsOn!==true)return;
   this.rows=msg.data.rows;this.rowsId=msg.data.id;this.removing=false;
   d.dispatchEvent(new d.defaultView.CustomEvent('DngNewTabSuggestions',{detail:Cu.cloneInto({query:msg.data.query,rows:msg.data.rows},d.defaultView)}));
   return;
  }
  if(msg.name==='NewTab:Media'&&this.instance===msg.data.instance&&d.documentURI==='about:dalinira-newtab'&&d.defaultView.document===d){
   d.dispatchEvent(new d.defaultView.CustomEvent('DngNewTabMedia',{detail:Cu.cloneInto({kind:msg.data.kind,data:msg.data.data},d.defaultView)}));
   return;
  }
  if(msg.name==='NewTab:State'&&this.instance===msg.data.instance&&d.documentURI==='about:dalinira-newtab'&&d.defaultView.document===d)this.state(msg.data.state);
 }
}
