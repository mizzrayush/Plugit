#include "LabInternal.h"
#include <cstdio>
#include <sstream>
#include <string>

namespace plugit::model::detail {

namespace {

std::string toCssHex(uint32_t argb)
{
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "#%06x", argb & 0x00FFFFFFu);
    return buf;
}

std::string escapeHtmlText(const std::string& in)
{
    std::string out;
    out.reserve(in.size() + 8);
    for (char c : in) {
        if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '&') out += "&amp;";
        else if (c == '"') out += "&quot;";
        else out.push_back(c);
    }
    return out;
}

const char* modeLabelForWeb(LabMode m) noexcept
{
    switch (m) {
    case LabMode::Instrument:  return "INSTRUMENT";
    case LabMode::FxChain:     return "FX CHAIN";
    case LabMode::DrumKit:     return "DRUM KIT";
    case LabMode::MidiFx:      return "MIDI FX";
    case LabMode::Granular:    return "GRANULAR";
    case LabMode::Mastering:   return "MASTERING";
    case LabMode::ZdfPhysical: return "ZDF / DATIT";
    }
    return "SYNTH";
}

} // namespace

void populateLabWebViewSkin(
    PatchDocument& doc,
    const LabRecipe& recipe,
    const LabPlannedVoiceAndFx& plan,
    std::mt19937&)
{
    auto& sc = doc.scene();
    const bool showKeyboard = (recipe.mode != LabMode::FxChain && recipe.mode != LabMode::Mastering);
    const std::string bgHex = toCssHex(sc.backgroundColor);
    const std::string plateHex = toCssHex(sc.plateColor);
    const std::string accHex = toCssHex(sc.accentColor);
    const std::string txtHex = toCssHex(sc.textColor);
    const std::string titleEsc = escapeHtmlText(plan.generatedTitle.empty() ? "Plugit Lab Synth" : plan.generatedTitle);
    const std::string badge = modeLabelForWeb(recipe.mode);
    const bool isLight = (recipe.panelTheme == LabPanelTheme::Day || recipe.panelSkin == LabPanelSkinChoice::GlassLight);
    const std::string borderCol = isLight ? "rgba(15,23,42,0.16)" : "rgba(255,255,255,0.10)";
    const std::string radius = (recipe.panelLayout == LabPanelLayoutChoice::PixelFlat) ? "0px" : "12px";

    std::ostringstream html;
    html << "<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
         << "<title>" << titleEsc << "</title>\n"
         << "<link rel=\"stylesheet\" href=\"styles.css\">\n</head>\n<body>\n"
         << "<div class=\"shell\">\n"
         << "  <header class=\"topbar\">\n"
         << "    <div class=\"brand\">\n"
         << "      <span class=\"dot\"></span>\n"
         << "      <h1>" << titleEsc << "</h1>\n"
         << "      <span class=\"badge\">" << badge << "</span>\n"
         << "    </div>\n"
         << "    <div class=\"meters\">\n"
         << "      <div class=\"m-track\"><div id=\"meterL\" class=\"m-fill\"></div></div>\n"
         << "      <div class=\"m-track\"><div id=\"meterR\" class=\"m-fill\"></div></div>\n"
         << "    </div>\n"
         << "  </header>\n"
         << "  <section class=\"scope-card\">\n"
         << "    <canvas id=\"labCanvas\" width=\"860\" height=\"150\"></canvas>\n"
         << "  </section>\n"
         << "  <main id=\"knobGrid\" class=\"knob-grid\"></main>\n";
    if (showKeyboard) {
        html << "  <footer id=\"kb\" class=\"kb-dock\" aria-label=\"Playable keyboard\"></footer>\n";
    }
    html << "</div>\n<script src=\"app.js\"></script>\n</body>\n</html>\n";

    std::ostringstream css;
    css << ":root{--bg:" << bgHex << ";--plate:" << plateHex << ";--acc:" << accHex
        << ";--txt:" << txtHex << ";--brd:" << borderCol << ";--rad:" << radius << ";}\n"
        << "*{box-sizing:border-box;margin:0;padding:0;font-family:system-ui,-apple-system,sans-serif;}\n"
        << "body{background:radial-gradient(circle at 22% 10%,rgba(255,255,255,0.06),transparent 42%),var(--bg);"
        << "color:var(--txt);height:100vh;overflow:hidden;user-select:none;}\n"
        << ".shell{display:flex;flex-direction:column;height:100vh;padding:12px;gap:10px;}\n"
        << ".topbar{display:flex;align-items:center;justify-content:space-between;background:var(--plate);"
        << "border:1px solid var(--brd);border-radius:var(--rad);padding:8px 14px;}\n"
        << ".brand{display:flex;align-items:center;gap:10px;}\n"
        << ".dot{width:9px;height:9px;border-radius:50%;background:var(--acc);box-shadow:0 0 10px var(--acc);}\n"
        << ".brand h1{font-size:14px;letter-spacing:0.10em;text-transform:uppercase;font-weight:700;}\n"
        << ".badge{font-size:10px;letter-spacing:0.14em;padding:2px 8px;border:1px solid var(--acc);"
        << "color:var(--acc);border-radius:999px;font-weight:700;}\n"
        << ".meters{display:flex;gap:5px;align-items:center;}\n"
        << ".m-track{width:88px;height:7px;background:rgba(0,0,0,0.28);border-radius:999px;overflow:hidden;}\n"
        << ".m-fill{height:100%;width:4%;background:linear-gradient(90deg,var(--acc),#ffffff);transition:width 60ms linear;}\n"
        << ".scope-card{background:var(--plate);border:1px solid var(--brd);border-radius:var(--rad);padding:6px;}\n"
        << "#labCanvas{width:100%;height:112px;display:block;border-radius:calc(var(--rad) * 0.6);background:rgba(0,0,0,0.24);}\n"
        << ".knob-grid{flex:1;min-height:0;display:grid;grid-template-columns:repeat(auto-fill,minmax(92px,1fr));"
        << "gap:8px;overflow:auto;background:var(--plate);border:1px solid var(--brd);border-radius:var(--rad);padding:10px;}\n"
        << ".knob-cell{display:flex;flex-direction:column;align-items:center;justify-content:center;gap:4px;"
        << "padding:6px;border:1px solid var(--brd);border-radius:calc(var(--rad) * 0.7);cursor:ns-resize;}\n"
        << ".knob-lbl{font-size:10px;opacity:0.85;text-align:center;white-space:nowrap;overflow:hidden;text-overflow:ellipsis;max-width:86px;}\n"
        << ".knob-val{font-size:9px;color:var(--acc);font-weight:700;}\n"
        << ".kb-dock{display:flex;gap:2px;height:76px;background:rgba(0,0,0,0.22);padding:4px;"
        << "border:1px solid var(--brd);border-radius:var(--rad);}\n"
        << ".wk{flex:1;background:#f1f5f9;color:#0f172a;border-radius:4px;border:1px solid rgba(15,23,42,0.18);"
        << "display:flex;align-items:flex-end;justify-content:center;padding-bottom:4px;font-size:9px;cursor:pointer;}\n"
        << ".wk.active{background:var(--acc);color:#041016;}\n"
        << ".bk{width:20px;margin:0 -10px;height:62%;z-index:2;background:#111827;border-radius:0 0 4px 4px;cursor:pointer;}\n"
        << ".bk.active{background:var(--acc);}\n";

    std::ostringstream js;
    js << "(function(){\n"
       << "  const grid=document.getElementById('knobGrid');\n"
       << "  const cv=document.getElementById('labCanvas');\n"
       << "  const ctx=cv.getContext('2d');\n"
       << "  const mL=document.getElementById('meterL');\n"
       << "  const mR=document.getElementById('meterR');\n"
       << "  let rmsL=0,rmsR=0,phase=0,paramsState=[];\n"
       << "  const acc=getComputedStyle(document.documentElement).getPropertyValue('--acc').trim()||'#22d3ee';\n"
       << "  function drawKnobArc(svg,norm){\n"
       << "    const arc=svg.querySelector('.val-arc');\n"
       << "    const ptr=svg.querySelector('.ptr');\n"
       << "    const c=144.5;\n"
       << "    arc.setAttribute('stroke-dashoffset',String(c*(1-Math.max(0,Math.min(1,norm))*0.75)));\n"
       << "    const ang=-135+Math.max(0,Math.min(1,norm))*270;\n"
       << "    ptr.setAttribute('transform','rotate('+ang+' 30 30)');\n"
       << "  }\n"
       << "  function renderKnobs(list){\n"
       << "    paramsState=list||[];\n"
       << "    grid.innerHTML='';\n"
       << "    paramsState.slice(0,24).forEach((p,idx)=>{\n"
       << "      const cell=document.createElement('div');\n"
       << "      cell.className='knob-cell';\n"
       << "      const svgNS='http://www.w3.org/2000/svg';\n"
       << "      const svg=document.createElementNS(svgNS,'svg');\n"
       << "      svg.setAttribute('viewBox','0 0 60 60');svg.setAttribute('width','50');svg.setAttribute('height','50');\n"
       << "      svg.innerHTML='<circle cx=\"30\" cy=\"30\" r=\"23\" fill=\"none\" stroke=\"rgba(255,255,255,0.14)\" stroke-width=\"4\" stroke-dasharray=\"108.4 144.5\" transform=\"rotate(135 30 30)\"/>'+"
       << "        '<circle class=\"val-arc\" cx=\"30\" cy=\"30\" r=\"23\" fill=\"none\" stroke=\"'+acc+'\" stroke-width=\"4\" stroke-linecap=\"round\" stroke-dasharray=\"144.5\" transform=\"rotate(135 30 30)\"/>'+"
       << "        '<circle cx=\"30\" cy=\"30\" r=\"16\" fill=\"rgba(0,0,0,0.45)\" stroke=\"rgba(255,255,255,0.18)\" stroke-width=\"1.2\"/>'+"
       << "        '<g class=\"ptr\"><line x1=\"30\" y1=\"30\" x2=\"30\" y2=\"16\" stroke=\"#fff\" stroke-width=\"2\" stroke-linecap=\"round\"/></g>';\n"
       << "      let norm=(typeof p.norm==='number')?p.norm:0.5;\n"
       << "      const lbl=document.createElement('div');lbl.className='knob-lbl';lbl.textContent=p.label||p.param||('P'+(idx+1));\n"
       << "      const val=document.createElement('div');val.className='knob-val';val.textContent=Math.round(norm*100)+'%';\n"
       << "      drawKnobArc(svg,norm);\n"
       << "      cell.appendChild(svg);cell.appendChild(lbl);cell.appendChild(val);\n"
       << "      cell.ondblclick=()=>{norm=0.5;drawKnobArc(svg,norm);val.textContent='50%';if(window.__PLUGIT__)window.__PLUGIT__.setParam(p.id,norm);};\n"
       << "      cell.onpointerdown=(ev)=>{\n"
       << "        const sy=ev.clientY,sn=norm;cell.setPointerCapture(ev.pointerId);\n"
       << "        const move=(e)=>{norm=Math.max(0,Math.min(1,sn+(sy-e.clientY)/140));drawKnobArc(svg,norm);val.textContent=Math.round(norm*100)+'%';if(window.__PLUGIT__)window.__PLUGIT__.setParam(p.id,norm);};\n"
       << "        const up=()=>{cell.removeEventListener('pointermove',move);cell.removeEventListener('pointerup',up);};\n"
       << "        cell.addEventListener('pointermove',move);cell.addEventListener('pointerup',up);\n"
       << "      };\n"
       << "      grid.appendChild(cell);\n"
       << "    });\n"
       << "  }\n"
       << "  const kb=document.getElementById('kb');\n"
       << "  if(kb){\n"
       << "    const blacks=new Set([1,3,6,8,10]);\n"
       << "    const names=['C','C#','D','D#','E','F','F#','G','G#','A','A#','B'];\n"
       << "    for(let n=48;n<=72;++n){\n"
       << "      const isB=blacks.has(n%12);\n"
       << "      const k=document.createElement('div');k.className=isB?'bk':'wk';\n"
       << "      if(!isB&&n%12===0)k.textContent='C'+(Math.floor(n/12)-1);\n"
       << "      k.title=names[n%12]+(Math.floor(n/12)-1);\n"
       << "      const down=()=>{k.classList.add('active');if(window.__PLUGIT__)window.__PLUGIT__.noteOn(n,108);};\n"
       << "      const up=()=>{k.classList.remove('active');if(window.__PLUGIT__)window.__PLUGIT__.noteOff(n);};\n"
       << "      k.onpointerdown=down;k.onpointerup=up;k.onpointerleave=up;k.onpointercancel=up;\n"
       << "      kb.appendChild(k);\n"
       << "    }\n"
       << "  }\n"
       << "  if(window.__PLUGIT__){\n"
       << "    window.__PLUGIT__.getParams().then(renderKnobs);\n"
       << "    window.__PLUGIT__.onTelemetry((t)=>{\n"
       << "      rmsL=Math.max(0,Math.min(1,t.rmsL||0));rmsR=Math.max(0,Math.min(1,t.rmsR||0));\n"
       << "      if(mL)mL.style.width=(Math.min(100,Math.max(3,rmsL*140)))+'%';\n"
       << "      if(mR)mR.style.width=(Math.min(100,Math.max(3,rmsR*140)))+'%';\n"
       << "    });\n"
       << "    window.__PLUGIT__.onParamChanged(()=>{window.__PLUGIT__.getParams().then(renderKnobs);});\n"
       << "  }\n"
       << "  function frame(){\n"
       << "    const w=cv.width,h=cv.height,mid=h*0.5;\n"
       << "    ctx.clearRect(0,0,w,h);\n"
       << "    ctx.strokeStyle='rgba(255,255,255,0.06)';ctx.lineWidth=1;\n"
       << "    ctx.beginPath();ctx.moveTo(0,mid);ctx.lineTo(w,mid);ctx.stroke();\n"
       << "    const amp=10+(rmsL+rmsR)*48;phase+=0.06+(rmsL+rmsR)*0.08;\n"
       << "    ctx.strokeStyle=acc;ctx.lineWidth=2.4;ctx.beginPath();\n"
       << "    for(let x=0;x<w;x+=4){\n"
       << "      const nx=x/w;const env=Math.sin(nx*Math.PI);\n"
       << "      const y=mid+Math.sin(nx*18+phase)*amp*env+Math.sin(nx*31-phase*1.4)*amp*0.35*env;\n"
       << "      if(x===0)ctx.moveTo(x,y);else ctx.lineTo(x,y);\n"
       << "    }\n"
       << "    ctx.stroke();requestAnimationFrame(frame);\n"
       << "  }\n"
       << "  requestAnimationFrame(frame);\n"
       << "})();\n";

    sc.useWebViewUi = true;
    sc.webUiHtml = html.str();
    sc.webUiCss = css.str();
    sc.webUiJs = js.str();
}

} // namespace plugit::model::detail
