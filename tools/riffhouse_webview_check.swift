import Cocoa
import WebKit
let root = URL(fileURLWithPath: CommandLine.arguments[1]), chartFile = CommandLine.arguments[2], out = CommandLine.arguments[3]
class H: NSObject, WKURLSchemeHandler {
  func webView(_ w: WKWebView, start t: WKURLSchemeTask) {
    let u = t.request.url!; var p = u.path; if p.isEmpty || p == "/" { p = "/index.html" }
    let f = p == "/rhvideo/real" ? URL(fileURLWithPath: CommandLine.arguments[4]) : p == "/rhvideo/riff" ? URL(fileURLWithPath: CommandLine.arguments[5]) : root.appendingPathComponent(String(p.dropFirst()))
    guard let d = try? Data(contentsOf: f) else { t.didReceive(HTTPURLResponse(url: u, statusCode: 404, httpVersion: nil, headerFields: [:])!); t.didFinish(); return }
    let m = p.hasPrefix("/rhvideo/") ? (f.pathExtension == "mov" ? "video/quicktime" : "video/mp4") : p.hasSuffix(".js") ? "text/javascript" : p.hasSuffix(".css") ? "text/css" : "text/html"
    t.didReceive(HTTPURLResponse(url: u, statusCode: 200, httpVersion: nil, headerFields: ["Content-Type": m, "Content-Length": "\(d.count)"])!); t.didReceive(d); t.didFinish()
  }
  func webView(_ w: WKWebView, stop t: WKURLSchemeTask) {}
}
let app = NSApplication.shared; app.setActivationPolicy(.accessory)
let c = WKWebViewConfiguration(); c.setURLSchemeHandler(H(), forURLScheme: "juce")
let chart = try! String(contentsOfFile: chartFile, encoding: .utf8)
let mock = #"""
(()=>{const L={},charts=__CHARTS__;const S=window.__sim={pos:0,playing:false,rate:1,miss:()=>false,wrong:false,saved:null,calls:[],speed:1,len:1e9};let chart=null,t0=performance.now();
const live=()=>{const now=performance.now(),dt=(now-t0)/1000;t0=now;if(S.playing){S.pos+=dt*S.rate*S.speed;const end=Math.min(S.len,chart?Math.max(...chart.notes.map(n=>n[0]+n[1]))+2:1e9);if(S.pos>=end){S.playing=false}}
let held=[];if(chart&&S.playing)chart.notes.forEach((n,i)=>{if(Math.abs(n[0]-S.pos)<0.09&&!S.miss(n,i))held.push(n[2])});
(L.rhLive||[]).forEach(f=>f({hz:0,clarity:0,rms:held.length?0.05:0,held,chroma:[],playing:S.playing,pos:S.pos,busy:false,cc:[]}))};
setInterval(live,1000/60);
const H={rhListCharts:()=>Object.values(charts).map(c=>({id:c.id,title:c.title,instrument:c.instrument,notes:c.notes.length,bpm:c.bpm,positions:!!c.positions})),rhLoadChart:id=>{chart=JSON.parse(JSON.stringify(charts[id]));S.pos=0;S.playing=false;return chart},rhTransport:(on,p)=>{setTimeout(()=>{S.playing=on;S.pos=p},40);return{}},rhSetRate:r=>{S.rate=r;return{}},rhStatsLoad:()=>S.saved||window.__preset||"",rhStatsSave:t=>{S.saved=t;return{ok:true}},rhVideoInfo:id=>S.video?{name:id,found:true,tooBig:false}:null,rhVideoPick:()=>{S.video=true;return{name:"x"}},rhLessonLoad:()=>"",rhLessonSave:()=>true,rhJournalLoad:()=>"",rhJournalSave:()=>({ok:true})};
window.__JUCE__={backend:{addEventListener:(e,f)=>{(L[e]=L[e]||[]).push(f)},emitEvent:(e,p)=>{S.calls.push([p.name,...p.params]);const h=H[p.name];setTimeout(()=>(L["__juce__complete"]||[]).forEach(f=>f({promiseId:p.resultId,result:h?h(...p.params):null})),5)}},initialisationData:{__juce__platform:[],__juce__functions:[]}};})();
"""#
let riff = #"""
{"riffChart": 1, "id": "riff", "title": "Mountains test", "instrument": "guitar", "bpm": 120, "notes": [[1.0, 0.2, 52, 1, 7, 4, -1], [1.25, 0.2, 53, 1, 8, 0, -1], [1.5, 0.2, 55, 1, 10, 1, -1], [1.75, 0.2, 56, 1, 11, 1, -1], [2.0, 0.2, 59, 2, 9, 0, -1], [2.25, 0.2, 60, 2, 10, 1, -1], [2.5, 0.2, 62, 2, 12, 1, -1], [2.75, 0.2, 64, 3, 9, 0, -1], [3.0, 0.2, 52, 1, 7, 4, -1], [3.25, 0.2, 53, 1, 8, 0, -1], [3.5, 0.2, 55, 1, 10, 1, -1], [3.75, 0.2, 56, 1, 11, 1, -1], [4.0, 0.2, 59, 2, 9, 0, -1], [4.25, 0.2, 60, 2, 10, 1, -1], [4.5, 0.2, 62, 2, 12, 1, -1], [4.75, 0.2, 64, 3, 9, 0, -1], [5.0, 0.2, 52, 1, 7, 4, -1], [5.25, 0.2, 53, 1, 8, 0, -1], [5.5, 0.2, 55, 1, 10, 1, -1], [5.75, 0.2, 56, 1, 11, 1, -1], [6.0, 0.2, 59, 2, 9, 0, -1], [6.25, 0.2, 60, 2, 10, 1, -1], [6.5, 0.2, 62, 2, 12, 1, -1], [6.75, 0.2, 64, 3, 9, 0, -1], [7.0, 0.4, 45, 0, 5, 0, 0], [7.0, 0.4, 52, 1, 7, 0, 0], [7.0, 0.4, 57, 2, 7, 0, 0], [7.5, 0.4, 45, 0, 5, 16, 1], [7.5, 0.4, 52, 1, 7, 16, 1], [7.5, 0.4, 57, 2, 7, 16, 1], [8.0, 0.4, 45, 0, 5, 0, 2], [8.0, 0.4, 52, 1, 7, 0, 2], [8.0, 0.4, 57, 2, 7, 0, 2], [8.5, 0.4, 45, 0, 5, 16, 3], [8.5, 0.4, 52, 1, 7, 16, 3], [8.5, 0.4, 57, 2, 7, 16, 3], [9.0, 0.2, 52, 1, 7, 4, -1], [9.25, 0.2, 53, 1, 8, 0, -1], [9.5, 0.2, 55, 1, 10, 1, -1], [9.75, 0.2, 56, 1, 11, 1, -1], [10.0, 0.2, 59, 2, 9, 0, -1], [10.25, 0.2, 60, 2, 10, 1, -1], [10.5, 0.2, 62, 2, 12, 1, -1], [10.75, 0.2, 64, 3, 9, 0, -1], [11.0, 0.2, 52, 1, 7, 4, -1], [11.25, 0.2, 53, 1, 8, 0, -1], [11.5, 0.2, 55, 1, 10, 1, -1], [11.75, 0.2, 56, 1, 11, 1, -1], [12.0, 0.2, 59, 2, 9, 0, -1], [12.25, 0.2, 60, 2, 10, 1, -1], [12.5, 0.2, 62, 2, 12, 1, -1], [12.75, 0.2, 64, 3, 9, 0, -1], [13.0, 0.2, 52, 1, 7, 4, -1], [13.25, 0.2, 53, 1, 8, 0, -1], [13.5, 0.2, 55, 1, 10, 1, -1], [13.75, 0.2, 56, 1, 11, 1, -1], [14.0, 0.2, 59, 2, 9, 0, -1], [14.25, 0.2, 60, 2, 10, 1, -1], [14.5, 0.2, 62, 2, 12, 1, -1], [14.75, 0.2, 64, 3, 9, 0, -1], [15.0, 0.4, 45, 0, 5, 0, 4], [15.0, 0.4, 52, 1, 7, 0, 4], [15.0, 0.4, 57, 2, 7, 0, 4], [15.5, 0.4, 45, 0, 5, 16, 5], [15.5, 0.4, 52, 1, 7, 16, 5], [15.5, 0.4, 57, 2, 7, 16, 5], [16.0, 0.4, 45, 0, 5, 0, 6], [16.0, 0.4, 52, 1, 7, 0, 6], [16.0, 0.4, 57, 2, 7, 0, 6], [16.5, 0.4, 45, 0, 5, 16, 7], [16.5, 0.4, 52, 1, 7, 16, 7], [16.5, 0.4, 57, 2, 7, 16, 7]], "positions": true, "tuning": [40, 45, 50, 55, 59, 64], "stringCount": 6, "chords": [[7.0, "A5"], [7.5, "A5"], [8.0, "A5"], [8.5, "A5"], [15.0, "A5"], [15.5, "A5"], [16.0, "A5"], [16.5, "A5"]], "anchors": [], "sections": [[0, "verse"], [9, "chorus"]], "backingLoaded": false}
"""#
let ids = "(()=>{const a=JSON.parse(decodeURIComponent(\"\(chart.addingPercentEncoding(withAllowedCharacters: .alphanumerics)!)\"));a.id='real';return {real:a,riff:\(riff)}})()"
// A locked or covered screen pauses animation frames; "clock" as the last argument drives them from a timer instead.
let clock = CommandLine.arguments.last == "clock" ? "window.requestAnimationFrame=f=>setTimeout(()=>f(performance.now()),16);" : ""
let errs = clock + "window.__errs=[];addEventListener('error',e=>__errs.push(String(e.message)));addEventListener('unhandledrejection',e=>__errs.push(String(e.reason)));const ce=console.error;console.error=(...a)=>{__errs.push(a.map(String).join(' '));ce(...a)};"
c.userContentController.addUserScript(WKUserScript(source: errs + mock.replacingOccurrences(of: "__CHARTS__", with: ids), injectionTime: .atDocumentStart, forMainFrameOnly: true))
let win = NSPanel(contentRect: NSRect(x: 60, y: 60, width: 1000, height: 720), styleMask: [.titled, .nonactivatingPanel], backing: .buffered, defer: false)
win.title = "Riff House test (closes itself)"; win.level = .floating
let w = WKWebView(frame: win.contentView!.bounds, configuration: c); w.autoresizingMask = [.width, .height]; win.contentView!.addSubview(w); win.orderFrontRegardless()
w.load(URLRequest(url: URL(string: "juce://juce.backend/")!))
func js(_ s: String) async -> Any? { do { return try await w.callAsyncJavaScript(s, arguments: [:], in: nil, contentWorld: .page) } catch { return "JS ERROR \(error)" } }
func shot(_ n: String) async { if let i = try? await w.takeSnapshot(configuration: nil), let t = i.tiffRepresentation, let r = NSBitmapImageRep(data: t), let p = r.representation(using: .png, properties: [:]) { try? p.write(to: URL(fileURLWithPath: out + "/" + n + ".png")) } }
let wait = "const W=ms=>new Promise(r=>setTimeout(r,ms));"
Task { @MainActor in
  try? await Task.sleep(nanoseconds: 2_500_000_000)
  print(await js(wait + """
    document.getElementById('navRiffHouse').click();await W(200);document.querySelector('.rh-subnav [data-pane=songs]').click();await W(300);
    [...document.querySelectorAll('.rh-chart-card')].find(c=>/Fractured/.test(c.textContent)).click();await W(500);
    const v=document.getElementById('rhView');v.value='3d';v.dispatchEvent(new Event('change'));await W(1500);
    const noPlace=RH3D?__RH.chart.notes.length-__RH.plan.reduce((a,m)=>a+m.items.length,0):-1;
    return JSON.stringify({title:document.getElementById('rhChartTitle').textContent,view:v.value,ready:RH3D.ready,notes:__RH.chart.notes.length,noPlace,errs:__errs})
  """) ?? "nil")
  let vid = wait + "document.getElementById('rhVideoAdd').click();await W(2500);const v=document.getElementById('rhVideoEl');__RH.lesson.videoOffset=0;document.getElementById('rhStart').click();await W(400);document.getElementById('rhPlayBtn').click();await W(3000);const a={shown:!document.getElementById('rhVideo').hidden,dur:v.duration,size:v.videoWidth+'x'+v.videoHeight,t:+v.currentTime.toFixed(2),pos:+__sim.pos.toFixed(2),playing:!v.paused};let n=0,t=performance.now();while(performance.now()-t<2500){await Promise.race([new Promise(requestAnimationFrame).then(()=>n++),W(500)])}a.fps=+(n/2.5).toFixed(1);document.getElementById('rhPlayBtn').click();await W(500);a.pausedDrift=+(v.currentTime-__sim.pos).toFixed(3);const c=document.createElement('canvas');c.width=c.height=32;const g=c.getContext('2d');g.drawImage(v,0,0,32,32);const q=g.getImageData(0,0,32,32).data;let lo=255,hi=0;for(let i=0;i<q.length;i+=4){lo=Math.min(lo,q[i+1]);hi=Math.max(hi,q[i+1])}a.picture=lo+'-'+hi;const b=document.querySelector('.rh-video-bar').getBoundingClientRect(),st=document.querySelector('.rh-stage').getBoundingClientRect(),tr=document.querySelector('.rh-transport').getBoundingClientRect();a.barInside=b.bottom<=st.bottom;a.transportVisible=tr.bottom<=innerHeight;a.errs=__errs;return JSON.stringify(a)"
  print("mp4", await js(vid) ?? "nil"); await shot("mac_video")
  print("taps", await js(wait + "let bad=0;for(let s=0;s<6;s++)for(let f=0;f<=22;f++){const p=RH3D.spotAt(...RH3D.screenOf(s,f));if(!p||p.string!==s||p.fret!==f)bad++}return 'wrong spots: '+bad") ?? "nil")
  _ = await js("__sim.video=false")
  print(await js(wait + "document.querySelector('.rh-subnav [data-pane=songs]').click();await W(300);[...document.querySelectorAll('.rh-chart-card')].find(c=>/Mountains/.test(c.textContent)).click();await W(900);return 'loaded '+document.getElementById('rhChartTitle').textContent") ?? "nil")
  print("mov", await js(vid) ?? "nil"); await shot("mac_mov")
  print(await js(wait + "__sim.pos=__RH.chart.notes[0][0]-1;__RH.jump={to:__sim.pos,until:performance.now()+300};document.getElementById('rhPlayBtn').click();await W(1600);let n=0,t=performance.now();while(performance.now()-t<3000){await Promise.race([new Promise(requestAnimationFrame).then(()=>n++),W(500)])}return 'fps while playing 3D: '+(n/3).toFixed(1)") ?? "nil")
  await shot("mac_real3d")
  print(await js(wait + "document.querySelector('.rh-subnav [data-pane=songs]').click();await W(300);[...document.querySelectorAll('.rh-chart-card')].find(c=>/Mountains/.test(c.textContent)).click();await W(400);document.querySelector('[data-cam=player]').click();document.getElementById('rhPlayBtn').click();await W(2600);return JSON.stringify({hits:__RH.session.hits,misses:__RH.session.misses,errs:__errs})") ?? "nil")
  await shot("mac_player")
  print(await js(wait + "for(let i=0;i<60&&document.getElementById('rhResults').hidden;i++)await W(400);return document.querySelector('.rh-res-nums')?.innerText+' | saved '+(__sim.saved||'').length+' | '+JSON.stringify(__errs)") ?? "nil")
  await shot("mac_results"); exit(0)
}
DispatchQueue.main.asyncAfter(deadline: .now() + 110) { print("timeout"); exit(1) }
app.run()

