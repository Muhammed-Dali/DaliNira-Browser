// Host-boundary unit check; actor results are mocked. Rendering is covered by
// browser-gecko-audio-live-contained, not by this test.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import vm from 'node:vm';
const source=readFileSync(new URL('../../resources/gecko-host/chrome/content/page-operations.js',import.meta.url),'utf8');
let forwarded;
const wg={documentURI:{spec:'https://www.youtube.com/watch?v=fixture'},
  documentPrincipal:{isContentPrincipal:true,isSystemPrincipal:false,schemeIs:s=>['http','https'].includes(s)},
  getActor:()=>({sendQuery:async(name,data)=>{
    forwarded=data;
    return {documentId:'document-1',value:{ok:true,enabled:true,mediaCount:0,sampleRates:[]}};
  }})};
const browser={browsingContext:{currentWindowGlobal:wg}};
const tab={browser};
const context=vm.createContext({DngKeys:{testInput:false},DngPageTools:{enabled:false},
  DngTabs:{tabForBrowser:b=>b===browser?tab:null,documentId:()=> 'document-1'}});
vm.runInContext(source+'\nglobalThis.api=DngPageOperations;',context);
context.api.negotiate(['page-operations-v1','audio-effects-v1']);
const message={operation:'audio-parameters',documentId:'document-1',arguments:{}};
assert.equal((await context.api.command(tab,message)).value.ok,true);
assert.equal('localMediaUrl' in forwarded,false);
const local='http://127.0.0.1:8080/0123456789abcdef0123456789abcdef/player';
wg.documentURI.spec=local;
assert.equal((await context.api.command(tab,{...message,localMediaUrl:local})).value.ok,true);
assert.equal(forwarded.localMediaUrl,local);
for(const bad of [local+'?foreign=1',local.replace('8080','8081'),'file:///etc/passwd'])
  await assert.rejects(context.api.command(tab,{...message,localMediaUrl:bad}),/invalid-argument/);
await assert.rejects(context.api.command(tab,{...message,documentId:'stale',localMediaUrl:local}),/stale-document/);
console.log('PASS: production audio dispatch without a local grant, exact grant forwarding, and malformed/foreign/stale grant refusal (mock actor)');

// Exercise the actual configuration validator at the new document-start
// boundary; only the Gecko transport/shared-data service is mocked.
const audioSource=readFileSync(new URL('../../resources/gecko-host/chrome/content/DaliNiraAudio.sys.mjs',import.meta.url),'utf8');
const validator=vm.runInNewContext(audioSource.slice(audioSource.indexOf('function record('),
  audioSource.indexOf('// What the shared graph')).replace('export function configuration','function configuration')+'\nconfiguration;');
const shared=new Map();let flushes=0;
context.ChromeUtils={importESModule:path=>{
  assert.equal(path,'chrome://dng/content/DaliNiraAudio.sys.mjs');return {configuration:validator};
}};
context.Services={ppmm:{sharedData:{set:(k,v)=>shared.set(k,v),delete:k=>shared.delete(k),flush:()=>++flushes}}};
const config={enabled:true,forceRefresh:true,outputPreampDb:-24,bands:Array(32).fill(0),eqActive:false,
  bassDb:0,midDb:0,trebleDb:0,toneActive:false,stereoExpanderPercent:100,balance:0,spatialActive:false,
  reverb:{enabled:false,roomSizeMs:100,damping:0.5,wetDryDb:-12,hfRatio:0.5,inputGainDb:0},
  compressor:{enabled:false,thresholdDb:-24,ratio:2,attackMs:10,releaseMs:100,makeupDb:0,kneeDb:0},
  limiter:{enabled:false,ceilingDb:0,releaseMs:100,lookaheadMs:0,gainDb:0},
  bassEnhancer:{enabled:false,frequencyHz:80,gainDb:0,harmonicsPercent:0,width:1,mixPercent:0,deep:false},
  autoGain:{enabled:false,targetDbfs:-12,maxGainDb:0,speed:'medium',preset:''},
  crossfeed:{enabled:false,levelPercent:30,delayMs:0.3,cutoffHz:700},
  exciter:{enabled:false,amountPercent:40,frequencyHz:3000,mixPercent:30},
  levelling:{enabled:false,targetDb:-16,maxGainDb:12},
  night:{enabled:false,strengthPercent:50},
  loudness:{enabled:false,strengthPercent:50},
  parametric:{enabled:false,bands:[60,150,400,1500,5000,12000].map((freqHz,i)=>({type:i===0?1:i===5?2:0,freqHz,gainDb:0,q:1}))},
  dialogue:{enabled:false,strengthPercent:50},
  spatialAudio:{enabled:false,mode:'headphone',angleDeg:30,headphoneRoomPercent:35,rotateRoomPercent:45,mixPercent:100,widthPercent:50,rotationHz:0.08},
  policyMode:'balanced',panelVisible:false,activeSubpanel:'',allowedHost:''};
assert.equal(context.api.newTabAudioBootstrap,null);
browser.browsingContext.id=123;
context.api.configureAudio(tab,{config,localMediaUrl:local});
assert.equal(shared.get('DaliNiraAudio:123').localMediaUrl,local);
assert.equal(context.api.newTabAudioBootstrap.localMediaUrl,'');
assert.equal(JSON.stringify(context.api.newTabAudioBootstrap.config),JSON.stringify(config));
// A new tab never inherits another page's user-added site grant.
context.api.configureAudio(tab,{config:{...config,allowedHost:'dizi.example'},localMediaUrl:local});
assert.equal(context.api.newTabAudioBootstrap.config.allowedHost,'');
context.api.configureAudio(tab,{config,localMediaUrl:local});
assert.equal(flushes,3);
for(const bootstrap of [{config:{...config,source:'untrusted source'},localMediaUrl:''},
  {config,localMediaUrl:local+'?foreign=1'},{config,localMediaUrl:'file:///etc/passwd'}])
  assert.throws(()=>context.api.configureAudio(tab,bootstrap),/invalid-argument/);
assert.equal(flushes,3);
browser.browsingContext.id=456;
context.api.configureAudio(tab,{config:{...config,enabled:false},localMediaUrl:''});
assert.equal(shared.has('DaliNiraAudio:123'),false);
assert.equal(context.api.newTabAudioBootstrap.config.enabled,false);
context.api.negotiate(['page-operations-v1']);
assert.equal(context.api.newTabAudioBootstrap,null);
console.log('PASS: validated pre-load settings, capability-free new-tab inheritance, stale-context cleanup and feature-off refusal');

// Crossfeed at the host boundary: bounded values, nothing else.
const crossfeed={enabled:true,levelPercent:30,delayMs:0.3,cutoffHz:700};
const withCrossfeed=value=>({...config,crossfeed:value});
assert.equal(validator(withCrossfeed(crossfeed),true),true);
for(const bad of [{...crossfeed,levelPercent:101},{...crossfeed,delayMs:0},{...crossfeed,cutoffHz:2001},
  {...crossfeed,enabled:1},{...crossfeed,source:'x'},{enabled:true},undefined])
  assert.equal(validator(withCrossfeed(bad),true),false,JSON.stringify(bad));
console.log('PASS: crossfeed schema is bounded and closed');

// The page runtime builds the crossfeed circuit before the user limiter and
// builds nothing while it is off (fake Web Audio).
const template=readFileSync(new URL('../audio/resources/audio_effects_runtime.js.in',import.meta.url),'utf8');
const body=template.replace(/'%(23|25)'/g,'%$1').replace(/%26/g,'').replace(/%([1-9][0-9]*)/g,(_,n)=>'slot['+n+']');
// Frequencies and Q of web-equalizer-32.dl.
const EQ32_STAGES=[20,25,31,40,50,63,80,100,125,160,200,250,315,400,500,630,800,1000,1300,1600,2000,2500,3200,
  4000,5000,6300,8000,10000,12500,16000,20000,22000].map((frequency,i)=>({type:'peaking',frequency,
  q:[6,4.5636,4.2035,4.2071,4.3846,4.2373,4.3361,4.4721,4.2204,4.2708,4.4721,4.3846,4.2373,4.3361,4.3846,4.2373,
  4.3361,4.0692,4.304,4.6158,4.4721,4.2204,4.2708,4.4721,4.3846,4.2373,4.3361,4.4721,4.2204,4.2708,6,6][i]}));
async function runtimeWith(crossfeedConfig,exciterConfig={enabled:false},levellingConfig={enabled:false},autoGainConfig={enabled:false},nightConfig={enabled:false},dialogueConfig={enabled:false},loudnessConfig={enabled:false},parametricConfig={enabled:false},spatialAudioConfig={enabled:false}){
  const edges=[],created=[];
  class Param{constructor(v=0){this.value=v;}cancelScheduledValues(){}setValueAtTime(v){this.value=v;}
    setTargetAtTime(v){this.value=v;}linearRampToValueAtTime(v){this.value=v;}}
  class FakeNode{constructor(kind,options={}){this.kind=kind;this.type=options.type;this.options=options;created.push(this);
    for(const key of ['gain','frequency','Q','threshold','ratio','attack','release','knee','delayTime'])this[key]=new Param(options[key]??0);}
    connect(to,output=0,input=0){edges.push({from:this,to,output,input});return to;}
    disconnect(){for(let i=edges.length-1;i>=0;--i)if(edges[i].from===this)edges.splice(i,1);}}
  const nodeClass=kind=>class extends FakeNode{constructor(ctx,options){super(kind,options);}};
  const element={paused:false,ended:false,muted:false,volume:1,isConnected:true,currentSrc:'https://www.youtube.com/v.mp4',
    matches:()=>true,pause(){},addEventListener(){}};
  // The analyser returns a square wave of the node's current amplitude.
  class FakeAnalyser extends FakeNode{constructor(ctx,options={}){super('analyser',options);this.fftSize=options.fftSize;this.amplitude=0;}
    getFloatTimeDomainData(out){for(let i=0;i<out.length;++i)out[i]=i%2?this.amplitude:-this.amplitude;}}
  class FakeContext{constructor(){this.state='running';this.currentTime=0;this.sampleRate=48000;this.destination=new FakeNode('destination');}
    createMediaElementSource(){return new FakeNode('source');}addEventListener(){}resume(){}suspend(){}
    createBuffer(channels,length,sampleRate){const data=Array.from({length:channels},()=>new Float32Array(length));
      return {numberOfChannels:channels,length,sampleRate,getChannelData:c=>data[c]};}}
  const root={buildOutputGraph:(ctx,source,input)=>{source.connect(input);return {disconnect(){}};},
    eqTemplate:{preampGain:1,bands:EQ32_STAGES,limiter:{}},userLimiterTemplate:{threshold:-1,ratio:20,knee:0},
    autoGainTemplate:{fftSize:2048,detectorSmoothing:0.22,controlIntervalMs:60}};
  const slot={1:'',2:'',3:true,4:0,5:Array(32).fill(0),6:false,7:0,8:0,9:0,10:false,11:100,12:'',13:0,14:false,15:'',
    16:{enabled:false},17:'',18:{enabled:false},19:'',20:{enabled:true,ceilingDb:-1},21:{enabled:false},22:autoGainConfig,
    23:'balanced',24:false,25:'',27:['youtube.com'],28:null,29:crossfeedConfig,30:exciterConfig,31:levellingConfig,32:nightConfig,33:dialogueConfig,34:loudnessConfig,35:parametricConfig,36:spatialAudioConfig};
  const sandbox=vm.createContext({window:{__DALINIRA_WEB_DALI_OUTPUT__:root,AudioContext:FakeContext},slot,URL,console,WeakMap,Set,
    location:{protocol:'https:',hostname:'www.youtube.com',href:'https://www.youtube.com/',origin:'https://www.youtube.com'},
    document:{documentElement:{contains:()=>true},querySelectorAll:()=>[element],addEventListener(){}},
    Node:{ELEMENT_NODE:1},MutationObserver:class{observe(){}},queueMicrotask,setTimeout:()=>0,clearTimeout(){},
    setInterval:()=>1,clearInterval(){},AnalyserNode:FakeAnalyser,GainNode:nodeClass('gain'),BiquadFilterNode:nodeClass('biquad'),
    DynamicsCompressorNode:nodeClass('compressor'),DelayNode:nodeClass('delay'),ConvolverNode:nodeClass('convolver'),
    ChannelSplitterNode:nodeClass('splitter'),ChannelMergerNode:nodeClass('merger'),WaveShaperNode:nodeClass('shaper')});
  const result=await vm.runInContext(body,sandbox);
  assert.equal(result.error,'');assert.equal(result.mediaCount,1);
  return {root,edges,created,element,graph:[...root.graphList][0]};
}
{
  const off=await runtimeWith({...crossfeed,enabled:false});
  assert.equal(off.created.filter(node=>['delay','splitter','merger'].includes(node.kind)).length,0);
  assert.equal(off.root.needsGraphRebuild(off.graph,off.root.currentConfig),false);
  assert.equal(off.root.needsGraphRebuild(off.graph,{...off.root.currentConfig,crossfeed}),true);
}
{
  const {root,edges,created,graph}=await runtimeWith(crossfeed);
  const from=node=>edges.filter(edge=>edge.from===node);
  const only=kind=>created.filter(node=>node.kind===kind);
  const [split]=only('splitter'),[merge]=only('merger'),delays=only('delay');
  assert.equal(delays.length,2);
  const input=edges.find(edge=>edge.to===split).from;
  assert.equal(input.options.channelCount,2);
  assert.equal(input.options.channelCountMode,'explicit');
  assert.equal(input.options.channelInterpretation,'speakers');
  const close=(actual,expected)=>assert.ok(Math.abs(actual-expected)<1e-4,actual+' != '+expected);
  for(const [source,opposite] of [[0,1],[1,0]]){
    const dry=from(split).find(edge=>edge.output===source&&edge.to.kind==='gain').to;
    close(dry.gain.value,0.8696);
    assert.equal(from(dry)[0].to,merge);assert.equal(from(dry)[0].input,source);
    const delay=from(split).find(edge=>edge.output===source&&edge.to.kind==='delay').to;
    close(delay.delayTime.value,0.0003);
    const lowpass=from(delay)[0].to,cross=from(lowpass)[0].to;
    assert.equal(lowpass.type,'lowpass');assert.equal(lowpass.frequency.value,700);
    close(cross.gain.value,0.1304);
    assert.equal(from(cross)[0].to,merge);assert.equal(from(cross)[0].input,opposite);
  }
  assert.equal(from(merge)[0].to,graph.userLimiterInputGain);
  assert.equal(root.needsGraphRebuild(graph,root.currentConfig),false);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,crossfeed:{...crossfeed,enabled:false}}),true);
  // A live change updates the running nodes without a rebuild.
  root.applyEqParams(graph,{...root.currentConfig,crossfeed:{enabled:true,levelPercent:100,delayMs:1,cutoffHz:900}});
  close(graph.crossfeedDry[0].gain.value,1/1.5);close(graph.crossfeedCross[1].gain.value,0.5/1.5);
  close(graph.crossfeedDelays[0].delayTime.value,0.001);assert.equal(graph.crossfeedLowpasses[1].frequency.value,900);
}
console.log('PASS: crossfeed circuit, channel handling, levels, placement and live update (fake Web Audio)');

// Spatial audio (Uzamsal Ses): bounded closed schema, then the page circuit.
const spatialAudio={enabled:true,mode:'headphone',angleDeg:30,headphoneRoomPercent:35,rotateRoomPercent:45,mixPercent:100,widthPercent:50,rotationHz:0.08};
const withSpatialAudio=value=>({...config,spatialAudio:value});
assert.equal(validator(withSpatialAudio(spatialAudio),true),true);
for(const mode of ['speakers','rotate'])assert.equal(validator(withSpatialAudio({...spatialAudio,mode}),true),true);
for(const bad of [{...spatialAudio,mode:'sideways'},{...spatialAudio,angleDeg:19},{...spatialAudio,angleDeg:61},
  {...spatialAudio,rotationHz:0.6},{...spatialAudio,rotationHz:0.01},{...spatialAudio,mixPercent:101},
  {...spatialAudio,widthPercent:-1},{...spatialAudio,headphoneRoomPercent:NaN},{...spatialAudio,enabled:1},
  {...spatialAudio,source:'x'},{enabled:true},undefined])
  assert.equal(validator(withSpatialAudio(bad),true),false,JSON.stringify(bad));
console.log('PASS: spatial audio schema is bounded and closed');
{
  const crossfeedOn={enabled:true,levelPercent:30,delayMs:0.3,cutoffHz:700};
  const off=await runtimeWith(crossfeedOn);
  assert.equal(off.root.needsGraphRebuild(off.graph,{...off.root.currentConfig,spatialAudio}),true);
  const {root,created,graph}=await runtimeWith(crossfeedOn,undefined,undefined,undefined,undefined,undefined,undefined,undefined,spatialAudio);
  // Spatial audio replaces crossfeed: no crossfeed circuit while it is on.
  assert.equal(graph.crossfeedDry,null);
  assert.ok(graph.spatialAudioEnabled);
  assert.ok(created.filter(node=>node.kind==='delay').length>=6,'one delay per virtual source and ear');
  assert.equal(root.needsGraphRebuild(graph,root.currentConfig),false);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,spatialAudio:{...spatialAudio,mode:'speakers'}}),true);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,spatialAudio:{...spatialAudio,enabled:false}}),true);
  // A live change updates the running nodes without a rebuild.
  root.applyEqParams(graph,{...root.currentConfig,spatialAudio:{...spatialAudio,mixPercent:40}});
  assert.ok(Math.abs(graph.spatialAudioWet.gain.value-0.4)<1e-9,String(graph.spatialAudioWet.gain.value));
  assert.ok(Math.abs(graph.spatialAudioDry.gain.value-0.6)<1e-9,String(graph.spatialAudioDry.gain.value));
  for(const mode of ['speakers','rotate']){
    const other=await runtimeWith(crossfeedOn,undefined,undefined,undefined,undefined,undefined,undefined,undefined,{...spatialAudio,mode});
    assert.ok(other.graph.spatialAudioEnabled,mode);
    assert.equal(other.graph.crossfeedDry,null,mode);
    if(mode==='rotate'){
      // A quarter turn puts the centre source on the right: the left ear lags.
      other.graph.spatialAudioPhase=Math.PI/2-2*Math.PI*0.08*0.1;
      other.root.runSpatialAudioRotation(other.graph);
      const [left,right]=other.graph.spatialAudioPaths;
      assert.ok(left.delay.delayTime.value>0.0004&&left.delay.delayTime.value<0.0007,String(left.delay.delayTime.value));
      assert.equal(right.delay.delayTime.value,0);
      assert.ok(left.shelf.gain.value<-3&&right.shelf.gain.value>0,left.shelf.gain.value+' '+right.shelf.gain.value);
    }
  }
}
console.log('PASS: spatial audio circuit replaces crossfeed, rebuilds on mode/switch and updates live (fake Web Audio)');

// Exciter: bounded schema, then the parallel high-frequency path.
const exciter={enabled:true,amountPercent:40,frequencyHz:3000,mixPercent:30};
const withExciter=value=>({...config,exciter:value});
assert.equal(validator(withExciter(exciter),true),true);
for(const bad of [{...exciter,amountPercent:101},{...exciter,frequencyHz:999},{...exciter,frequencyHz:8001},
  {...exciter,mixPercent:-1},{...exciter,enabled:'yes'},{...exciter,curve:[]},{enabled:true},undefined])
  assert.equal(validator(withExciter(bad),true),false,JSON.stringify(bad));
console.log('PASS: exciter schema is bounded and closed');
{
  const off=await runtimeWith({enabled:false},{...exciter,enabled:false});
  assert.equal(off.created.filter(node=>node.kind==='shaper').length,0);
  assert.equal(off.root.needsGraphRebuild(off.graph,{...off.root.currentConfig,exciter}),true);
}
{
  const {root,edges,created,graph}=await runtimeWith({enabled:false},exciter);
  const from=node=>edges.filter(edge=>edge.from===node).map(edge=>edge.to);
  const close=(actual,expected)=>assert.ok(Math.abs(actual-expected)<1e-4,actual+' != '+expected);
  const [shaper]=created.filter(node=>node.kind==='shaper');
  const drive=edges.find(edge=>edge.to===shaper).from;
  const low=edges.find(edge=>edge.to===drive).from,high=from(shaper)[0],wet=from(high)[0],sum=from(wet)[0];
  const input=edges.find(edge=>edge.to===low).from,dry=from(input).find(node=>node!==low);
  assert.equal(low.type,'highpass');assert.equal(high.type,'highpass');
  assert.equal(low.frequency.value,3000);assert.equal(high.frequency.value,3000);
  assert.equal(shaper.options.oversample,'4x');
  assert.deepEqual(from(dry),[sum]);
  close(dry.gain.value,0.94);
  // Net transfer of the side path is wet * tanh(kx) / tanh(k), k = 2.2.
  close(drive.gain.value,2.2/4);close(wet.gain.value,0.15/Math.tanh(2.2));
  const curve=shaper.options.curve;
  for(let i=0;i<curve.length;++i){
    assert.ok(Math.abs(curve[i])<=1);close(curve[i],-curve[curve.length-1-i]);
  }
  assert.deepEqual(from(sum),[graph.userLimiterInputGain]);
  assert.equal(root.needsGraphRebuild(graph,root.currentConfig),false);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,exciter:{...exciter,enabled:false}}),true);
  // Live changes move gains and corner frequencies; the curve is never reassigned.
  root.applyEqParams(graph,{...root.currentConfig,exciter:{enabled:true,amountPercent:100,frequencyHz:5000,mixPercent:100}});
  close(drive.gain.value,1);close(wet.gain.value,0.5/Math.tanh(4));close(dry.gain.value,0.8);
  assert.equal(low.frequency.value,5000);assert.equal(high.frequency.value,5000);
}
console.log('PASS: exciter circuit, levels, symmetric bounded curve, placement and live update (fake Web Audio)');

// Levelling: bounded schema, the pure decision step, then the circuit.
const levelling={enabled:true,targetDb:-16,maxGainDb:12};
const withLevelling=value=>({...config,levelling:value});
assert.equal(validator(withLevelling(levelling),true),true);
for(const bad of [{...levelling,targetDb:-25},{...levelling,targetDb:-11},{...levelling,maxGainDb:19},
  {...levelling,maxGainDb:-1},{...levelling,enabled:1},{...levelling,source:'x'},{enabled:true},undefined])
  assert.equal(validator(withLevelling(bad),true),false,JSON.stringify(bad));
console.log('PASS: levelling schema is bounded and closed');
{
  const {root}=await runtimeWith({enabled:false});
  const amplitude=db=>Math.pow(10,db/20);
  const fresh=()=>root.createLevellingState(levelling);
  const run=(state,db,steps,peakDb=db)=>{
    for(let i=0;i<steps;++i)root.computeLevellingStep(state,db===null?0:amplitude(db)**2,
      db===null?0:amplitude(peakDb),100);
    return state.gainDb;
  };
  const close=(actual,expected)=>assert.ok(Math.abs(actual-expected)<0.1,actual+' != '+expected);
  const quiet=fresh();
  assert.equal(run(quiet,null,100),0);
  close(run(quiet,-26,200),10);
  close(run(quiet,null,300),10);
  close(run(quiet,-60,300),10);
  close(run(fresh(),-8,200),-8);
  close(run(fresh(),-45,300),12);
  // Slow up (1.5 dB/s), faster down (8 dB/s).
  const rate=fresh();
  assert.ok(run(rate,-26,1)<=0.1501);
  assert.ok(run(rate,-26,10)<=1.651);
  const falling=fresh();falling.gainDb=10;
  close(run(falling,-8,1,-30),9.2);
  // A peak that would clip pulls the gain down at once.
  const peaking=fresh();peaking.gainDb=10;
  assert.ok(run(peaking,-26,1,-3)<=2.0001);
  assert.ok(run(peaking,-26,5,-30)<=2.8);
}
console.log('PASS: levelling gates silence, rises slowly, falls fast and guards peaks');
{
  const autoGain={enabled:true,targetDbfs:-14,maxGainDb:12,speed:'medium',preset:'balanced'};
  const off=await runtimeWith({enabled:false},{enabled:false},{...levelling,enabled:false});
  assert.equal(off.created.filter(node=>node.kind==='analyser').length,0);
  assert.equal(off.root.needsGraphRebuild(off.graph,{...off.root.currentConfig,levelling}),true);
  const {root,edges,created,element,graph}=await runtimeWith({enabled:false},{enabled:false},levelling,autoGain);
  assert.equal(graph.autoGainNode,null);
  assert.equal(root.needsGraphRebuild(graph,root.currentConfig),false);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,levelling:{...levelling,enabled:false}}),true);
  const from=node=>edges.filter(edge=>edge.from===node).map(edge=>edge.to);
  const node=graph.levellingNode,input=edges.find(edge=>edge.to===node).from;
  const high=from(input).find(next=>next.type==='highpass'),shelf=from(high)[0],loudness=from(shelf)[0];
  assert.equal(high.frequency.value,38);
  assert.equal(shelf.type,'highshelf');assert.equal(shelf.frequency.value,1681);assert.equal(shelf.gain.value,4);
  assert.equal(loudness.kind,'analyser');
  const peaks=from(input).find(next=>next.kind==='analyser');
  assert.ok(peaks&&peaks!==loudness);
  assert.deepEqual(from(node),[graph.userLimiterInputGain]);
  assert.equal(created.filter(next=>next.kind==='analyser').length,2);
  const db=()=>20*Math.log10(node.gain.value);
  const play=(level,volume)=>{
    element.volume=volume;
    loudness.amplitude=peaks.amplitude=Math.pow(10,level/20)*volume;
    for(let i=0;i<200;++i)root.runLevellingStep(graph);
  };
  play(-26,1);assert.ok(Math.abs(db()-10)<0.1,String(db()));
  // Turning the page volume down must not be undone by levelling.
  play(-26,0.25);assert.ok(Math.abs(db()-10)<0.1,String(db()));
  element.muted=true;loudness.amplitude=peaks.amplitude=0;root.runLevellingStep(graph);
  assert.ok(Math.abs(db()-10)<0.1);element.muted=false;
  root.applyEqParams(graph,{...root.currentConfig,levelling:{...levelling,maxGainDb:6}});
  play(-26,1);assert.ok(Math.abs(db()-6)<0.1,String(db()));
  // A failed detector read leaves the sound unchanged and is reported.
  peaks.getFloatTimeDomainData=()=>{throw new Error('boom');};
  root.runLevellingStep(graph);
  assert.equal(node.gain.value,1);
  assert.match(root.lastRuntimeError,/Levelling/);
}
console.log('PASS: levelling circuit replaces auto gain, ignores page volume and fails safe (fake Web Audio)');

// Night mode: bounded schema, then bass cut, compression and a never-louder trim.
const night={enabled:true,strengthPercent:50};
const withNight=value=>({...config,night:value});
assert.equal(validator(withNight(night),true),true);
for(const bad of [{...night,strengthPercent:101},{...night,strengthPercent:-1},{...night,enabled:1},
  {...night,source:'x'},{enabled:true},undefined])
  assert.equal(validator(withNight(bad),true),false,JSON.stringify(bad));
console.log('PASS: night mode schema is bounded and closed');
{
  const off=await runtimeWith({enabled:false});
  assert.equal(off.created.filter(node=>node.type==='lowshelf'&&node.frequency.value===120).length,0);
  assert.equal(off.root.needsGraphRebuild(off.graph,{...off.root.currentConfig,night}),true);
  const {root,edges,graph}=await runtimeWith({enabled:false},{enabled:false},levelling,{enabled:false},night);
  const from=node=>edges.filter(edge=>edge.from===node).map(edge=>edge.to);
  const close=(actual,expected)=>assert.ok(Math.abs(actual-expected)<1e-4,actual+' != '+expected);
  const shelf=graph.nightShelf,compressor=graph.nightCompressor,trim=graph.nightTrim;
  assert.ok(from(graph.levellingNode).includes(shelf));
  assert.deepEqual(from(shelf),[compressor]);assert.deepEqual(from(compressor),[trim]);
  assert.deepEqual(from(trim),[graph.userLimiterInputGain]);
  assert.equal(shelf.type,'lowshelf');assert.equal(shelf.frequency.value,120);close(shelf.gain.value,-3);
  assert.equal(compressor.threshold.value,-24);close(compressor.ratio.value,4);close(compressor.attack.value,0.01);
  close(compressor.release.value,0.25);assert.equal(compressor.knee.value,6);
  close(20*Math.log10(trim.gain.value),-12.3);
  assert.equal(root.needsGraphRebuild(graph,root.currentConfig),false);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,night:{...night,enabled:false}}),true);
  root.applyEqParams(graph,{...root.currentConfig,night:{enabled:true,strengthPercent:100}});
  close(shelf.gain.value,-6);close(compressor.ratio.value,6);close(20*Math.log10(trim.gain.value),-15);
  // Quiet sound is never raised at any strength.
  for(let strength=0;strength<=100;strength+=5){
    const params=root.computeNightParams({strengthPercent:strength});
    assert.ok(0.6*24*(1-1/params.ratio)+20*Math.log10(params.trim)<=1e-9);
  }
}
console.log('PASS: night mode circuit, levels, placement, live update and no boost (fake Web Audio)');

// The stereo expander/balance stage must see two speaker channels: the raw
// splitter would silence the right side of mono and drop the 5.1 centre.
{
  const {root,edges,created,graph}=await runtimeWith({enabled:false});
  const before=created.length;
  root.rebuildActiveGraph(graph,{...root.currentConfig,stereoExpanderPercent:150,spatialActive:true});
  const split=created.slice(before).find(node=>node.kind==='splitter');
  const input=edges.find(edge=>edge.to===split).from;
  assert.equal(input.options.channelCount,2);
  assert.equal(input.options.channelCountMode,'explicit');
  assert.equal(input.options.channelInterpretation,'speakers');
}
console.log('PASS: stereo stage upmixes mono and downmixes surround before splitting');

// Dialogue clarity: bounded schema, then the mid/side circuit.
const dialogue={enabled:true,strengthPercent:50};
const withDialogue=value=>({...config,dialogue:value});
assert.equal(validator(withDialogue(dialogue),true),true);
for(const bad of [{...dialogue,strengthPercent:101},{...dialogue,strengthPercent:-1},{...dialogue,enabled:1},
  {...dialogue,source:'x'},{enabled:true},undefined])
  assert.equal(validator(withDialogue(bad),true),false,JSON.stringify(bad));
console.log('PASS: dialogue schema is bounded and closed');
{
  const off=await runtimeWith({enabled:false});
  assert.equal(off.created.filter(node=>node.type==='peaking'&&node.frequency.value===2500).length,0);
  assert.equal(off.root.needsGraphRebuild(off.graph,{...off.root.currentConfig,dialogue}),true);
  const {root,edges,created,graph}=await runtimeWith(crossfeed,{enabled:false},{enabled:false},{enabled:false},
    {enabled:false},dialogue);
  const from=node=>edges.filter(edge=>edge.from===node);
  const close=(actual,expected)=>assert.ok(Math.abs(actual-expected)<1e-4,actual+' != '+expected);
  const input=graph.dialogueInput,shelf=graph.dialogueShelf,peak=graph.dialoguePeak,side=graph.dialogueSide,
    trim=graph.dialogueTrim;
  assert.equal(input.options.channelCount,2);assert.equal(input.options.channelCountMode,'explicit');
  assert.equal(input.options.channelInterpretation,'speakers');
  assert.equal(shelf.type,'lowshelf');assert.equal(shelf.frequency.value,150);close(shelf.gain.value,-3);
  assert.equal(peak.type,'peaking');assert.equal(peak.frequency.value,2500);assert.equal(peak.Q.value,0.9);
  close(peak.gain.value,4);close(20*Math.log10(side.gain.value),-3);close(20*Math.log10(trim.gain.value),-1.5);
  // Flat-filter transfer from each input channel to each output channel.
  const split=from(input)[0].to;
  const merger=from(trim).length&&edges.find(edge=>edge.to===trim).from;
  const transfer=channel=>{
    const out=[0,0];
    const walk=(node,level)=>{for(const edge of from(node)){
      if(edge.to===merger){out[edge.input]+=level;continue;}
      walk(edge.to,level*(edge.to.kind==='gain'?edge.to.gain.value:1));}};
    for(const edge of from(split).filter(item=>item.output===channel))
      walk(edge.to,edge.to.kind==='gain'?edge.to.gain.value:1);
    return out;
  };
  const width=Math.pow(10,-3/20);
  close(transfer(0)[0],0.5+0.5*width);close(transfer(0)[1],0.5-0.5*width);
  close(transfer(1)[0],0.5-0.5*width);close(transfer(1)[1],0.5+0.5*width);
  // Placed before crossfeed.
  const crossfeedInput=from(trim)[0].to;
  assert.equal(from(crossfeedInput)[0].to.kind,'splitter');
  assert.equal(root.needsGraphRebuild(graph,root.currentConfig),false);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,dialogue:{...dialogue,enabled:false}}),true);
  root.applyEqParams(graph,{...root.currentConfig,dialogue:{enabled:true,strengthPercent:100}});
  close(shelf.gain.value,-6);close(peak.gain.value,8);close(20*Math.log10(side.gain.value),-6);
  close(20*Math.log10(trim.gain.value),-3);
  root.applyEqParams(graph,{...root.currentConfig,dialogue:{enabled:true,strengthPercent:0}});
  close(transfer(0)[0],1);close(transfer(0)[1],0);close(trim.gain.value,1);
}
console.log('PASS: dialogue circuit, mid/side signs, levels, placement and live update (fake Web Audio)');

// A user-added site: one hostname per document, granted by the browser only.
const withHost=value=>({...config,allowedHost:value});
for(const good of ['','dizi.example','www.dizi.example','xn--rnek-5qa.example','a.xn--p1ai'])
  assert.equal(validator(withHost(good),true),true,good);
for(const bad of ['localhost','127.0.0.1','a..example','Dizi.example','dizi.example:80','dizi.example/','*.example',
  '-a.example','example',5,undefined])
  assert.equal(validator(withHost(bad),true),false,String(bad));
{
  const runtimes=[];
  const host=vm.createContext({AUDIO_DOMAINS:['youtube.com'],createAudioModules:()=>({}),renderAudioGraph:()=>{},
    createAudioRuntime:(scope,args,modules,domains)=>{runtimes.push(domains);return {ok:true};}});
  vm.runInContext(audioSource.replace(/^import .*$/gm,'').replace(/^export /gm,'')+'\nglobalThis.api=audioOperation;',host);
  const names=['GainNode','BiquadFilterNode','DynamicsCompressorNode','WaveShaperNode','DelayNode','ConvolverNode',
    'ChannelSplitterNode','ChannelMergerNode','AnalyserNode','MutationObserver'];
  const page=hostname=>{const win={document:{},location:{protocol:'https:',hostname,href:'https://'+hostname+'/'}};
    for(const name of names)win[name]=class{};
    for(const name of ['setTimeout','clearTimeout','setInterval','clearInterval','queueMicrotask'])win[name]=()=>0;
    return win;};
  const granted={...config,allowedHost:'dizi.example'};
  const site=page('dizi.example');
  await assert.rejects(host.api(page('other.example'),'audio-bootstrap',granted),/invalid-argument/);
  await assert.rejects(host.api(site,'audio-bootstrap',config),/invalid-argument/);
  await assert.rejects(host.api(site,'audio-band',{index:0,value:0}),/invalid-argument/);
  await host.api(site,'audio-bootstrap',granted);
  assert.deepEqual([...runtimes.at(-1)],['youtube.com','dizi.example']);
  await host.api(site,'audio-band',{index:0,value:0});
  // Removing the site may only switch the running document off.
  await assert.rejects(host.api(site,'audio-parameters',config),/invalid-argument/);
  await host.api(site,'audio-parameters',{...config,enabled:false});
  await assert.rejects(host.api(site,'audio-band',{index:0,value:0}),/invalid-argument/);
  await host.api(page('www.youtube.com'),'audio-bootstrap',config);
  assert.deepEqual([...runtimes.at(-1)],['youtube.com']);
}
console.log('PASS: a user-added site is granted per document by its exact hostname');

const loudness={enabled:true,strengthPercent:100};
const withLoudness=value=>({...config,loudness:value});
assert.equal(validator(withLoudness(loudness),true),true);
for(const bad of [{...loudness,strengthPercent:101},{...loudness,strengthPercent:-1},{...loudness,enabled:1},
  {...loudness,source:'x'},{enabled:true},undefined])
  assert.equal(validator(withLoudness(bad),true),false,JSON.stringify(bad)||'missing');
console.log('PASS: quiet-volume compensation schema is bounded and closed');
{
  const off=await runtimeWith({enabled:false});
  assert.equal(off.graph.loudnessBands.length,0);
  assert.equal(off.root.needsGraphRebuild(off.graph,{...off.root.currentConfig,loudness}),true);
  const {root,edges,element,graph}=await runtimeWith({enabled:false},{enabled:false},{enabled:false},{enabled:false},
    {enabled:true,strengthPercent:50},{enabled:false},loudness);
  const bands=graph.loudnessBands;
  assert.equal(bands.length,32);
  assert.deepEqual(bands.map(n=>[n.type,n.options.frequency,n.options.Q]),EQ32_STAGES.map(s=>[s.type,s.frequency,s.q]));
  // After night mode, before the user's limiter.
  const into=node=>edges.filter(edge=>edge.to===node).map(edge=>edge.from);
  assert.ok(into(bands[0]).includes(graph.nightTrim));
  for(let i=1;i<bands.length;++i)assert.ok(into(bands[i]).includes(bands[i-1]));
  // Above 50% the boost may exceed the page's attenuation, so a limiter follows.
  const guard=graph.loudnessGuard;
  assert.equal(guard.kind,'compressor');
  assert.deepEqual([guard.options.threshold,guard.options.ratio,guard.options.knee],[-1,20,0]);
  assert.ok(into(guard).includes(bands[31]));
  assert.ok(edges.some(edge=>edge.from===guard&&edge.to.kind==='gain'));
  // The shape is the Sony WF-1000XM4 (Relaxed, Super Review) preset, with 1 kHz at 0 dB.
  const {readFile}=await import('node:fs/promises');
  const preset=JSON.parse(await readFile(new URL(
    '../../resources/eq-presets/autoeq/Sony_WF-1000XM4_Relaxed_preset_1.json',import.meta.url),'utf8')).bands;
  const near=(value,expected)=>assert.ok(Math.abs(value-expected)<0.05,value+' != '+expected);
  const at=(volume,strengthPercent=100)=>root.computeLoudnessParams({strengthPercent},volume);
  at(0.01).gains.forEach((gain,i)=>near(gain,preset[i]-preset[17]));
  near(at(1).amount,0);near(at(0.5).amount,0.708);near(at(0.5,50).amount,0.354);near(at(0.2).amount,1);
  near(at(0.2,50).amount,0.822);near(at(0).amount,0);  // muted or silent
  near(at(0.5,50).gains[4],4.04);near(at(0.2,50).gains[4],9.37);near(at(0.2).gains[4],11.4);
  near(root.computeLoudnessParams({},0.5).amount,0.354);
  // What the 32 filters add together never exceeds the page's own attenuation.
  const peakDb=gains=>{
    let peak=-Infinity;
    for(let step=0;step<=300;++step){
      const w=2*Math.PI*20*Math.pow(1000,step/300)/48000;let total=0;
      EQ32_STAGES.forEach((stage,i)=>{
        const a=Math.pow(10,gains[i]/40),w0=2*Math.PI*stage.frequency/48000,alpha=Math.sin(w0)/(2*stage.q);
        const magnitude=(g)=>Math.hypot((1+g)+(-2*Math.cos(w0))*Math.cos(w)+(1-g)*Math.cos(2*w),
          2*Math.cos(w0)*Math.sin(w)-(1-g)*Math.sin(2*w));
        total+=20*Math.log10(magnitude(alpha*a)/magnitude(alpha/a));
      });
      peak=Math.max(peak,total);
    }
    return peak;
  };
  for(let volume=0.05;volume<=1;volume+=0.05){
    const attenuation=-20*Math.log10(Math.min(1,volume));
    assert.ok(peakDb(at(volume,50).gains)<=attenuation+0.05,'boost above attenuation at '+volume);
    assert.ok(peakDb(at(volume).gains)<=Math.min(17,2*attenuation)+0.05,'boost above the curve at '+volume);
  }
  // The page's volume control moves the compensation, mute removes it.
  near(bands[4].gain.value,0);
  element.volume=0.2;root.applyEqParams(graph,root.currentConfig);
  near(bands[4].gain.value,11.4);assert.ok(bands[11].gain.value<-5);
  element.muted=true;root.applyEqParams(graph,root.currentConfig);
  for(const band of bands)near(band.gain.value,0);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,loudness:{...loudness,enabled:false}}),true);
}
console.log('PASS: quiet-volume Sony curve, placement, volume following and bounded boost (fake Web Audio)');
// Faz J: six-band parametric EQ.
const peq={enabled:true,bands:[
  {type:1,freqHz:60,gainDb:4,q:0.9},{type:0,freqHz:150,gainDb:-2,q:2},{type:3,freqHz:400,gainDb:0,q:2},
  {type:4,freqHz:1500,gainDb:0,q:0.5},{type:5,freqHz:5000,gainDb:0,q:4},{type:6,freqHz:20000,gainDb:15,q:10}]};
const withPeq=value=>({...config,parametric:value});
const bandWith=patch=>({enabled:true,bands:[{...peq.bands[0],...patch},...peq.bands.slice(1)]});
assert.equal(validator(withPeq(peq),true),true);
for(const bad of [bandWith({type:7}),bandWith({type:-1}),bandWith({type:1.5}),bandWith({type:'peaking'}),
  bandWith({freqHz:19}),bandWith({freqHz:20001}),bandWith({gainDb:15.5}),bandWith({gainDb:-15.5}),bandWith({q:0.05}),
  bandWith({q:10.5}),bandWith({q:NaN}),bandWith({source:'x'}),{enabled:true,bands:peq.bands.slice(1)},
  {enabled:true,bands:[...peq.bands,peq.bands[0]]},{enabled:true},{...peq,enabled:1},{...peq,extra:1},undefined])
  assert.equal(validator(withPeq(bad),true),false,JSON.stringify(bad)||'missing');
console.log('PASS: parametric EQ schema is bounded and closed');
{
  const off=await runtimeWith({enabled:false});
  assert.equal(off.graph.parametricNodes.length,0);
  assert.equal(off.root.needsGraphRebuild(off.graph,{...off.root.currentConfig,parametric:peq}),true);
  const off4={enabled:false};
  const {root,edges,graph}=await runtimeWith(off4,off4,off4,off4,off4,off4,off4,peq);
  const nodes=graph.parametricNodes;
  assert.deepEqual(nodes.map(n=>n.type),['lowshelf','peaking','lowpass','highpass','notch','bandpass']);
  assert.deepEqual(nodes.map(n=>n.frequency.value),[60,150,400,1500,5000,20000]);
  assert.deepEqual(nodes.map(n=>n.gain.value),[4,-2,0,0,0,15]);
  // Web Audio reads low/high pass Q in dB; the dial means a linear Q everywhere.
  const near=(value,expected)=>assert.ok(Math.abs(value-expected)<0.001,value+' != '+expected);
  near(nodes[1].Q.value,2);near(nodes[2].Q.value,6.0206);near(nodes[3].Q.value,-6.0206);near(nodes[4].Q.value,4);
  // A chain of six, between the preamp / 32-band EQ and the fixed safety limiter.
  const into=node=>edges.filter(edge=>edge.to===node).map(edge=>edge.from);
  assert.equal(into(nodes[0])[0].kind,'gain');
  for(let i=1;i<6;++i)assert.ok(into(nodes[i]).includes(nodes[i-1]));
  assert.ok(edges.some(edge=>edge.from===nodes[5]&&edge.to.kind==='compressor'));
  // Live change keeps the nodes and updates type, frequency and Q together.
  root.currentConfig.parametric=bandWith({type:3,freqHz:90,gainDb:0,q:1});
  assert.equal(root.needsGraphRebuild(graph,root.currentConfig),false);
  root.applyEqParams(graph,root.currentConfig);
  assert.equal(graph.parametricNodes[0],nodes[0]);
  assert.equal(nodes[0].type,'lowpass');near(nodes[0].frequency.value,90);near(nodes[0].Q.value,0);
  assert.equal(root.needsGraphRebuild(graph,{...root.currentConfig,parametric:{...peq,enabled:false}}),true);
}
console.log('PASS: parametric EQ types, Q units, placement and live update (fake Web Audio)');

// After the native PipeWire bridge is rebuilt, Gecko keeps playing a video
// whose audio output failed without sound; a pause/resume does not reopen it,
// a seek does (live tests 2026-12-13). The host asks every frame of a playing
// tab to seek its playing media to where it is. Only in a host that plays into
// DaliNira's sink (PULSE_SINK), only for a playing tab, never a closing one.
{
  const calls=[];
  const mc={isPlaying:true};
  const frames=[
    {currentWindowGlobal:{innerWindowId:11,getActor:name=>({sendQuery:async(message,data)=>{
      calls.push([name,message,data.documentId]);return {seeked:1};}})}},
    {currentWindowGlobal:{innerWindowId:12,getActor:name=>({sendQuery:async(message,data)=>{
      calls.push([name,message,data.documentId]);throw new Error('frame gone');}})}},
    {currentWindowGlobal:null}];
  const reopenTab={browser:{browsingContext:{mediaController:mc,getAllBrowsingContextsInSubtree:()=>frames}}};
  let sink='dalinira-audio-effects-1';
  const ctx=vm.createContext({DngKeys:{testInput:false},DngPageTools:{enabled:false},DngTabs:{},
    Services:{env:{get:name=>name==='PULSE_SINK'?sink:''}}});
  vm.runInContext(source+'\nglobalThis.api=DngPageOperations;',ctx);
  await assert.rejects(ctx.api.reopenAudioOutput(reopenTab),/invalid-argument/);  // audio not negotiated
  ctx.api.negotiate(['page-operations-v1','audio-effects-v1']);
  assert.deepEqual({...await ctx.api.reopenAudioOutput(reopenTab)},{reopened:true});
  assert.deepEqual(calls.map(call=>[...call]),[['DaliNiraPage','Page:AudioReopen','11'],['DaliNiraPage','Page:AudioReopen','12']]);
  calls.length=0;mc.isPlaying=false;
  assert.deepEqual({...await ctx.api.reopenAudioOutput(reopenTab)},{reopened:false});
  mc.isPlaying=true;sink='';
  assert.deepEqual({...await ctx.api.reopenAudioOutput(reopenTab)},{reopened:false});
  sink='dalinira-audio-effects-1';reopenTab.closing=true;
  assert.deepEqual({...await ctx.api.reopenAudioOutput(reopenTab)},{reopened:false});
  assert.deepEqual(calls,[]);
}
console.log('PASS: reopen audio output asks every frame of a playing tab of a DaliNira-sink host');

// The page side: only media that is playing is seeked, to where it is.
{
  const reseek=vm.runInNewContext(audioSource.slice(audioSource.indexOf('export function reseekPlayingMedia'))
    .replace('export function','function')+'\nreseekPlayingMedia;');
  const media=(paused,ended,readyState,time)=>({paused,ended,readyState,seeks:0,time,
    get currentTime(){return this.time;},set currentTime(value){++this.seeks;this.time=value;}});
  const list=[media(false,false,4,12.5),media(true,false,4,3),media(false,true,4,9),media(false,false,0,0)];
  const doc={querySelectorAll:selector=>{assert.equal(selector,'audio, video');return list;}};
  assert.equal(reseek(doc),1);
  assert.deepEqual(list.map(item=>item.seeks),[1,0,0,0]);
  assert.equal(list[0].currentTime,12.5);
}
console.log('PASS: only playing media is seeked, to its current position');
