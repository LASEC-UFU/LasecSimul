// Native module, loaded only when a dashboard is exported: a missing or broken native binary must
// never stop the whole extension from activating (v0.0.118-v0.0.122 shipped without node_modules and
// the top-level import made the activation fail, leaving the component palette empty).
import type * as ResvgModule from "@resvg/resvg-js";
import type { ProjectDocument } from "../project/ProjectTypes";
import type { PropertySchemaEntry, WebviewComponentCatalogEntry } from "../ui/webview/model";
import { componentBox, componentSymbolSvg, registerPackage } from "../ui/webview/componentSymbols";
import type { VisualDocument } from "../ui/webview/visualDocument";
import type { DashboardOutputBinding, DashboardParameterBinding, DashboardProviderPolicy } from "./DashboardProviderServer";

const ACTION_WIDGETS = new Set([
  "graphics.hmi_button", "graphics.hmi_lamp_button", "graphics.hmi_toggle", "graphics.hmi_switch",
  "graphics.numeric_input", "graphics.slider", "graphics.setpoint",
]);

interface RuntimeVisual {
  id: string;
  x: number;
  y: number;
  width: number;
  height: number;
  rotation: number;
  typeId: string;
  properties: Record<string, unknown>;
  symbol: string;
  slider?: { fillMaxWidth: number; thumbMinX: number; thumbTravel: number };
  selectValue?: boolean;
  nativeReadout?: boolean;
  binding?: { output: string; channel: number; scale: number; offset: number; decimals: number; unit: string; min: number; max: number; trend: boolean };
  trend?: { title: string; windowSeconds: number; yMin: number; yMax: number; showGrid: boolean; color: string };
  action?: { parameter: string; kind: "range" | "button" | "select"; mode: "set" | "toggle" | "momentary" | "increment"; min?: number; max?: number; step: number; value: string | number | boolean; releaseValue: string | number | boolean; initialValue: string | number | boolean; options?: Array<{ value: string; label: string }>; label: string };
}

interface RuntimePage { id: string; name: string; width: number; height: number; visuals: RuntimeVisual[]; navigation: Array<{ label: string; targetPageId: string }> }

export interface DashboardVisualRuntimeBuild {
  runtimeJs: Buffer;
  runtimeCss: Buffer;
  previewPng: Buffer;
  policy: DashboardProviderPolicy;
}

/** Builds a standalone, read-only HMI viewer. It deliberately does not ship the LasecSimul editor bundle. */
export function buildDashboardVisualRuntime(
  document: VisualDocument,
  project: ProjectDocument,
  catalog: readonly WebviewComponentCatalogEntry[],
  simulationCapabilities: readonly ("pause" | "resume" | "reset" | "step")[] = ["pause", "resume", "reset"],
): DashboardVisualRuntimeBuild {
  if (simulationCapabilities.some((capability) => !["pause", "resume", "reset", "step"].includes(capability))) {
    throw new Error("Unsupported dashboard simulation capability.");
  }
  const catalogByType = new Map(catalog.map((item) => [item.typeId, item]));
  const componentById = new Map(project.components.map((component) => [component.id, component]));
  const renderedTypeIds = new Set(document.pages.flatMap((page) => page.elements.map((element) => {
    const owner = element.componentId ? componentById.get(element.componentId) : undefined;
    return owner?.typeId ?? element.typeId;
  }).filter((typeId): typeId is string => typeof typeId === "string" && typeId.length > 0)));
  // The installed catalog can contain thousands of heavy SVG packages. Register only symbols
  // actually projected into this dashboard; bulk registration costs time and retains unused
  // package data in the extension host's global symbol registry.
  for (const typeId of renderedTypeIds) {
    const item = catalogByType.get(typeId);
    if (!item) continue;
    if (item.package || item.logicSymbolPackage || item.boardPackage) {
      registerPackage(item.typeId, item.package, item.logicSymbolPackage, item.boardPackage);
    }
  }
  const components = componentById;
  const parameters: Record<string, DashboardParameterBinding> = {};
  const outputs: Record<string, DashboardOutputBinding> = {};
  const outputByComponent = new Map<string, string>();
  const parameterNameByTarget = new Map<string, string>();
  let nextParameter = 1;

  const pages: RuntimePage[] = document.pages.map((page) => ({
    id: page.id,
    name: page.name,
    width: page.width,
    height: page.height,
    navigation: (page.navigation ?? []).map(({ label, targetPageId }) => ({ label, targetPageId })),
    visuals: page.elements.map((element) => {
      const owner = element.componentId ? components.get(element.componentId) : undefined;
      if (element.componentId && !owner) throw new Error(`Dashboard visual ${element.id} references missing component ${element.componentId}.`);
      const typeId = owner?.typeId ?? element.typeId;
      if (!typeId) throw new Error(`Dashboard visual ${element.id} has no renderable type.`);
      if (typeId.startsWith("graphics.") && !catalogByType.has(typeId)) {
        throw new Error(`Dashboard graphic is not present in the installed LasecSimul catalog: ${typeId}`);
      }
      const properties = {
        ...(catalogByType.get(typeId)?.defaultProperties ?? {}),
        ...(owner?.properties ?? {}),
        ...(element.properties ?? {}),
      };
      const liveSources = ["", "B", "C"].map((suffix) => stringProperty(properties[`bindSource${suffix}`]));
      if (liveSources[1] || liveSources[2]) {
        throw new Error(`Dashboard visual ${element.id} uses secondary live bindings. This export profile supports one scalar or channel readout per visual.`);
      }
      const box = componentBox(typeId, properties);
      let nativeReadout = Boolean(liveSources[0]) && typeId === "graphics.value_display";
      const decimals = Math.min(6, Math.max(0, Math.trunc(finiteProperty(properties.bindDecimals) ?? 2)));
      const unit = stringProperty(properties.bindUnit);
      const readoutMarker = `${decimals ? `-.${"-".repeat(decimals)}` : "-"}${unit ? ` ${unit}` : ""}`;
      let symbol = componentSymbolSvg(typeId, nativeReadout ? { ...properties, __g_text: readoutMarker } : properties);
      if (nativeReadout) {
        const escapedMarker = xmlText(readoutMarker);
        const anchor = `>${escapedMarker}</text>`;
        if (symbol.includes(anchor)) symbol = symbol.replace(anchor, ` data-dashboard-readout="${xmlAttribute(element.id)}"${anchor}`);
        else nativeReadout = false;
      }
      const sliderArtwork = typeId === "graphics.slider" ? markDashboardSliderArtwork(symbol) : undefined;
      if (sliderArtwork) symbol = sliderArtwork.symbol;
      assertSafeSvgFragment(symbol, element.id);
      const runtimeVisual: RuntimeVisual = {
        id: element.id,
        x: element.visual.x,
        y: element.visual.y,
        width: element.visual.width,
        height: element.visual.height,
        rotation: element.visual.rotation ?? 0,
        typeId,
        properties,
        symbol: `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${box.width} ${box.height}" preserveAspectRatio="none">${symbol}</svg>`,
        ...(sliderArtwork ? { slider: sliderArtwork.geometry } : {}),
        ...(nativeReadout ? { nativeReadout: true } : {}),
      };
      if (typeId === "graphics.hmi.trend" || typeId === "graphics.math.trend") {
        const candidateColor = stringProperty(properties.color);
        runtimeVisual.trend = {
          title: stringProperty(properties.title),
          windowSeconds: Math.max(1, finiteProperty(properties.windowSeconds) ?? 30),
          yMin: finiteProperty(properties.yMin) ?? 0,
          yMax: finiteProperty(properties.yMax) ?? 0,
          showGrid: properties.showGrid !== false,
          color: /^(#[0-9a-fA-F]{3,8}|[a-zA-Z]+|rgba?\([^<>"']*\))$/.test(candidateColor) ? candidateColor : "#2563eb",
        };
      }

      const sourceId = liveSources[0];
      if (sourceId) {
        const source = components.get(sourceId);
        const sourceTypeId = source?.typeId;
        const readoutFormat = sourceTypeId ? catalogByType.get(sourceTypeId)?.readoutFormat : undefined;
        if (!source || !sourceTypeId || !readoutFormat || readoutFormat.kind === "vectorHistory") {
          throw new Error(`Dashboard visual ${element.id} binds to ${sourceId}, which has no supported scalar/channel/bitmask Core readout.`);
        }
        const channelCount = readoutFormat.kind === "channelHistory" ? readoutFormat.channels : 1;
        const channel = finiteProperty(properties.bindChannel) ?? 0;
        if (!Number.isInteger(channel) || channel < 0 || channel >= channelCount) {
          throw new Error(`Dashboard visual ${element.id} selects an unavailable channel on ${sourceId}.`);
        }
        let output = outputByComponent.get(sourceId);
        if (!output) {
          output = `output_${Object.keys(outputs).length + 1}`;
          outputByComponent.set(sourceId, output);
          outputs[output] = {
            componentId: sourceId,
            typeId: sourceTypeId,
            readoutFormat: readoutFormat.kind === "scalar"
              ? { kind: "scalar" }
              : { kind: readoutFormat.kind, channels: readoutFormat.channels },
          };
        }
      runtimeVisual.binding = {
          output,
          channel,
          scale: finiteProperty(properties.bindScale) ?? 1,
          offset: finiteProperty(properties.bindOffset) ?? 0,
          decimals: Math.min(8, Math.max(0, Math.trunc(finiteProperty(properties.bindDecimals) ?? 1))),
          unit: stringProperty(properties.bindUnit),
          min: finiteProperty(properties.bindMin) ?? 0,
          max: finiteProperty(properties.bindMax) ?? 100,
          trend: typeId === "graphics.hmi.trend" || typeId === "graphics.math.trend",
        };
      }

      if (ACTION_WIDGETS.has(typeId)) {
        const targetId = stringProperty(properties.actionTarget);
        const property = stringProperty(properties.actionProperty);
        if (targetId || property) {
          if (!targetId || !property) throw new Error(`Dashboard action ${element.id} must declare both actionTarget and actionProperty.`);
          const target = components.get(targetId);
          if (!target) throw new Error(`Dashboard action ${element.id} references missing target ${targetId}.`);
          const targetProperty = (target.properties as Record<string, unknown>)[property];
          if (targetProperty === undefined) throw new Error(`Dashboard action ${element.id} references missing property ${property} on ${targetId}.`);
          const key = `${targetId}\0${property}`;
          let parameter = parameterNameByTarget.get(key);
          const minimum = finiteProperty(properties.actionMin) ?? finiteProperty(properties.min);
          const maximum = finiteProperty(properties.actionMax) ?? finiteProperty(properties.max);
          if (!parameter) {
            parameter = `parameter_${nextParameter++}`;
            parameterNameByTarget.set(key, parameter);
            parameters[parameter] = { componentId: targetId, property, schema: valueSchema(targetProperty, target, property, catalogByType.get(target.typeId), minimum, maximum) };
          }
          const propertySchema = catalogByType.get(target.typeId)?.propertySchema?.find((entry) => entry.id === property);
          const enumOptions = typeof targetProperty === "string" ? propertySchema?.options?.map((option) => ({ value: option.value, label: option.label })) : undefined;
          runtimeVisual.action = {
            parameter,
            kind: enumOptions?.length ? "select" : typeId === "graphics.slider" || typeId === "graphics.numeric_input" || typeId === "graphics.setpoint" ? "range" : "button",
            mode: ["toggle", "momentary", "increment"].includes(stringProperty(properties.actionMode)) ? stringProperty(properties.actionMode) as "toggle" | "momentary" | "increment" : "set",
            ...(minimum !== undefined ? { min: minimum } : {}),
            ...(maximum !== undefined ? { max: maximum } : {}),
            step: finiteProperty(properties.actionStep) ?? 1,
            value: scalarProperty(properties.actionValue, targetProperty),
            releaseValue: scalarProperty(properties.actionReleaseValue, false),
            initialValue: scalarProperty(targetProperty, 0),
            ...(enumOptions?.length ? { options: enumOptions } : {}),
            label: stringProperty(properties.title) || stringProperty(properties.label) || stringProperty(owner?.label) || "Controlar",
          };
          if (enumOptions?.length) {
            const markedSymbol = markDashboardSelectValue(runtimeVisual.symbol, element.id);
            if (markedSymbol) {
              runtimeVisual.symbol = markedSymbol;
              runtimeVisual.selectValue = true;
            }
          }
        }
      }
      return runtimeVisual;
    }),
  }));

  const runtimeData = { documentId: document.id, title: document.title, startPageId: document.startPageId, pages };
  const startPage = pages.find((page) => page.id === document.startPageId)!;
  const previewSvg = renderPageSvg(startPage);
  const previewScale = Math.min(1, 1920 / startPage.width, 1080 / startPage.height);
  const { Resvg } = require("@resvg/resvg-js") as typeof ResvgModule;
  const previewPng = Buffer.from(new Resvg(previewSvg, {
    fitTo: { mode: "width", value: Math.max(1, Math.round(startPage.width * previewScale)) },
    background: "#101820",
    font: { loadSystemFonts: true, defaultFontFamily: "Arial" },
  }).render().asPng());

  return {
    runtimeJs: Buffer.from(runtimeScript(runtimeData), "utf8"),
    runtimeCss: Buffer.from(runtimeStyles, "utf8"),
    previewPng,
    policy: { parameters, outputs, capabilities: [...new Set(simulationCapabilities)] },
  };
}

function renderPageSvg(page: RuntimePage): string {
  const visuals = page.visuals.map((visual) => {
    const rotate = visual.rotation ? ` transform="rotate(${visual.rotation} ${visual.x + visual.width / 2} ${visual.y + visual.height / 2})"` : "";
    const actionFill = visual.action ? `<rect x="${visual.x}" y="${visual.y}" width="${visual.width}" height="${visual.height}" fill="transparent"/>` : "";
    const binding = visual.binding ? `<g data-dashboard-binding="${xmlAttribute(visual.id)}"><text data-dashboard-readout="${xmlAttribute(visual.id)}" x="${visual.x + visual.width - 8}" y="${visual.y + 20}" text-anchor="end" fill="#f8fafc" stroke="#101820" stroke-width="3" paint-order="stroke" font-family="Arial,sans-serif" font-size="14">--</text><rect x="${visual.x + 8}" y="${visual.y + visual.height - 8}" width="${Math.max(0, visual.width - 16)}" height="4" rx="2" fill="#334155" opacity="${visual.binding.trend ? "0" : "0.9"}"/><rect data-dashboard-meter="${xmlAttribute(visual.id)}" x="${visual.x + 8}" y="${visual.y + visual.height - 8}" width="0" height="4" rx="2" fill="#38bdf8" opacity="${visual.binding.trend ? "0" : "1"}"/><polyline data-dashboard-trend="${xmlAttribute(visual.id)}" points="" fill="none" stroke="#38bdf8" stroke-width="3" stroke-linecap="round" stroke-linejoin="round" opacity="${visual.binding.trend ? "1" : "0"}"/></g>` : "";
    return `<g${rotate}><svg x="${visual.x}" y="${visual.y}" width="${visual.width}" height="${visual.height}" viewBox="0 0 ${visual.width} ${visual.height}" preserveAspectRatio="none">${visual.symbol}</svg>${actionFill}${binding}</g>`;
  }).join("");
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${page.width}" height="${page.height}" viewBox="0 0 ${page.width} ${page.height}"><rect width="100%" height="100%" fill="#101820"/><style>.symbol-stroke{stroke:#e5edf5;stroke-width:2;fill:none;stroke-linecap:round;stroke-linejoin:round}.symbol-stroke--thick{stroke-width:3}.symbol-stroke--accent{stroke:#38bdf8}.symbol-text{fill:#e5edf5;font-size:13px;font-weight:700;stroke:none}.symbol-text--accent{fill:#38bdf8}</style>${visuals}</svg>`;
}

function runtimeScript(data: unknown): string {
  const json = JSON.stringify(data).replace(/</g, "\\u003c");
  return `(() => {
"use strict";
const dashboard=${json};
const root=document.getElementById('dashboard');
const esc=s=>String(s).replace(/[&<>\"']/g,c=>({'&':'&amp;','<':'&lt;','>':'&gt;','\"':'&quot;',"'":'&#39;'}[c]));
const niceStep=(span,count)=>{const raw=span/Math.max(1,count),power=Math.pow(10,Math.floor(Math.log10(Math.max(raw,1e-12)))),n=raw/power;return(n<=1?1:n<=2?2:n<=5?5:10)*power};
function trendMarkup(v,history){
 const c=v.trend||{},b=v.binding||{},properties=v.properties||{},w=Number(properties.width)>0?Math.min(v.width,Number(properties.width)):v.width,h=Number(properties.height)>0?Math.min(v.height,Number(properties.height)):v.height,windowSeconds=Math.max(1,c.windowSeconds||30),last=history[history.length-1],now=last?last[0]:performance.now()/1000;
 let y0=Number(c.yMin)||0,y1=Number(c.yMax)||0;
 if(!(y1>y0)){const vals=history.map(p=>p[1]).filter(Number.isFinite),low=vals.length?Math.min(...vals):0,high=vals.length?Math.max(...vals):1,pad=Math.max((high-low)*.1,Math.abs(high)*.05,1e-6);y0=low-pad;y1=high+pad}
 const title=c.title||'',top=title?50:16,L=56,T=top,W=Math.max(10,w-76),H=Math.max(10,h-top-42),bottom=T+H,parts=[];
 const n=v=>Math.round(v*100)/100,fmt=(v,d=3)=>Number.isFinite(v)?v.toLocaleString('pt-BR',{maximumFractionDigits:d}):'—',px=x=>L+((x+windowSeconds)/windowSeconds)*W,py=y=>T+(1-(y-y0)/(y1-y0))*H;
 parts.push('<rect x="'+(v.x+.5)+'" y="'+(v.y+.5)+'" width="'+n(Math.max(0,w-1))+'" height="'+n(Math.max(0,h-1))+'" rx="10" fill="#f7f9fc" stroke="#cbd5e1"/>');
 if(title)parts.push('<text x="'+(v.x+20)+'" y="'+(v.y+32)+'" font-size="18" font-weight="700" fill="#0f172a">'+esc(title)+'</text>');
 const status=history.length?'':'sem leitura',readout=last?fmt(last[1],b.decimals??2)+(b.unit?' '+esc(b.unit):''):'—';
 parts.push('<text x="'+(v.x+w-20)+'" y="'+(v.y+32)+'" text-anchor="end" font-size="16" font-weight="700" fill="'+(status?'#b45309':(c.color||'#2563eb'))+'">'+(status||readout)+'</text>');
 const xStep=niceStep(windowSeconds,Math.max(2,Math.round(W/80))),yStep=niceStep(y1-y0,Math.max(2,Math.round(H/50)));
 for(let x=Math.ceil(-windowSeconds/xStep)*xStep;x<=xStep*1e-9;x+=xStep){const X=v.x+px(x);if(c.showGrid!==false)parts.push('<line x1="'+n(X)+'" y1="'+(v.y+T)+'" x2="'+n(X)+'" y2="'+(v.y+bottom)+'" stroke="#e2e8f0"/>');parts.push('<text x="'+n(X)+'" y="'+(v.y+bottom+17)+'" text-anchor="middle" font-size="12" fill="#475569">'+fmt(Math.abs(x)<xStep*1e-9?0:x,1)+'</text>')}
 for(let y=Math.ceil(y0/yStep)*yStep;y<=y1+yStep*1e-9;y+=yStep){const Y=v.y+py(y);if(c.showGrid!==false)parts.push('<line x1="'+(v.x+L)+'" y1="'+n(Y)+'" x2="'+(v.x+L+W)+'" y2="'+n(Y)+'" stroke="#e2e8f0"/>');parts.push('<text x="'+(v.x+L-7)+'" y="'+n(Y)+'" text-anchor="end" dominant-baseline="middle" font-size="12" fill="#475569">'+fmt(y)+'</text>')}
 if(y0<=0&&y1>=0)parts.push('<line x1="'+(v.x+L)+'" y1="'+n(v.y+py(0))+'" x2="'+(v.x+L+W)+'" y2="'+n(v.y+py(0))+'" stroke="#475569" stroke-width="1.2"/>');
 parts.push('<rect x="'+(v.x+L)+'" y="'+(v.y+T)+'" width="'+n(W)+'" height="'+n(H)+'" fill="none" stroke="#cbd5e1"/>');
 parts.push('<text x="'+(v.x+L+W)+'" y="'+(v.y+bottom+32)+'" text-anchor="end" font-family="Cambria Math,Times New Roman,serif" font-style="italic" font-size="15" fill="#0f172a">t (s)</text>');
 const visible=history.filter(p=>p[0]>=now-windowSeconds),points=visible.map(p=>(px(p[0]-now)-L).toFixed(2)+','+(py(p[1])-T).toFixed(2)).join(' ');
 if(visible.length>1)parts.push('<svg x="'+(v.x+L)+'" y="'+(v.y+T)+'" width="'+n(W)+'" height="'+n(H)+'" overflow="hidden"><polyline data-dashboard-trend="'+esc(v.id)+'" points="'+points+'" fill="none" stroke="'+(c.color||'#2563eb')+'" stroke-width="2" stroke-linejoin="round"/></svg>');
 return parts.join('');
}
let active=dashboard.pages.find(p=>p.id===dashboard.startPageId)||dashboard.pages[0];
const values=new Map(),trends=new Map(),trendLastTimestamp=new Map(),pendingParameterValues=new Map(),parameterWritesInFlight=new Set();
const telemetryMetrics=window.__lazecTelemetryMetrics={outputSnapshots:0,coreSamplesGenerated:0,coreSamplesEvicted:0,coreSamplesCleared:0,coreHistoryClockRewinds:0,coreHistoryExplicitResets:0,coreSamplesReceived:0,samplesInferredDropped:0,chartSamplesApplied:0,snapshotFallbacks:0};
let snapshotFallbackActive=false;
for(const p of dashboard.pages)for(const v of p.visuals)if(v.action&&!values.has(v.action.parameter))values.set(v.action.parameter,v.action.initialValue);
function render(){
 if(!active)return;
 root.replaceChildren();
 const nav=document.createElement('nav');nav.className='dashboard-pages';
 nav.hidden=dashboard.pages.length<=1;
 for(const p of dashboard.pages){const b=document.createElement('button');b.type='button';b.textContent=p.name;b.setAttribute('aria-current',String(p.id===active.id));b.addEventListener('click',()=>{active=p;render()});nav.appendChild(b)}
 root.appendChild(nav);
 const status=document.createElement('div');status.className='dashboard-status';status.setAttribute('role','status');status.hidden=!snapshotFallbackActive;if(snapshotFallbackActive){status.setAttribute('data-severity','warning');status.textContent='Histórico temporal indisponível; gráfico atualizado por snapshots do Core.'}root.appendChild(status);
 const chromeHeight=(nav.hidden?0:nav.getBoundingClientRect().height)+(status.hidden?0:status.getBoundingClientRect().height);
 const stageScale=Math.max(.1,Math.min(root.clientWidth/active.width,Math.max(1,root.clientHeight-chromeHeight)/active.height));
 const stage=document.createElement('section');stage.className='dashboard-stage';stage.style.width=(active.width*stageScale)+'px';stage.style.height=(active.height*stageScale)+'px';stage.style.aspectRatio='auto';
 stage.innerHTML='<svg class="dashboard-canvas" xmlns="http://www.w3.org/2000/svg" viewBox="0 0 '+active.width+' '+active.height+'" role="img" aria-label="'+esc(active.name)+'"><rect width="100%" height="100%" fill="#101820"/>'+active.visuals.map(v=>{const r=v.rotation?' transform="rotate('+v.rotation+' '+(v.x+v.width/2)+' '+(v.y+v.height/2)+')"':'';const b=v.binding?(v.binding.trend?'<g data-dashboard-trend-layer="'+esc(v.id)+'">'+trendMarkup(v,[])+'</g>':v.nativeReadout?'':'<g><text data-dashboard-readout="'+esc(v.id)+'" x="'+(v.x+v.width-8)+'" y="'+(v.y+20)+'" text-anchor="end" fill="#f8fafc" stroke="#101820" stroke-width="3" paint-order="stroke" font-family="Arial,sans-serif" font-size="14">--</text><rect x="'+(v.x+8)+'" y="'+(v.y+v.height-8)+'" width="'+Math.max(0,v.width-16)+'" height="4" rx="2" fill="#334155" opacity="0.9"/><rect data-dashboard-meter="'+esc(v.id)+'" x="'+(v.x+8)+'" y="'+(v.y+v.height-8)+'" width="0" height="4" rx="2" fill="#38bdf8"/></g>'):'';const symbolMarkup=v.binding?.trend?'':'<svg x="'+v.x+'" y="'+v.y+'" width="'+v.width+'" height="'+v.height+'" viewBox="0 0 '+v.width+' '+v.height+'" preserveAspectRatio="none">'+v.symbol+'</svg>';return '<g data-dashboard-visual-id="'+esc(v.id)+'"'+r+'>'+symbolMarkup+b+'</g>'}).join('')+'</svg>';
 for(const v of active.visuals){
  if(!v.action)continue;
  const control=document.createElement(v.action.kind==='range'?'input':v.action.kind==='select'?'select':'button');
  if(v.action.kind==='range'){
   control.type='range';control.min=String(v.action.min??0);control.max=String(v.action.max??100);
   const authoredValue=v.typeId==='graphics.slider'?Number(v.properties.value):NaN;
   control.value=String(Number.isFinite(authoredValue)?authoredValue:(typeof values.get(v.action.parameter)==='number'?values.get(v.action.parameter):v.action.value));
   control.setAttribute('aria-label',v.action.label);
   if(v.typeId==='graphics.slider'&&v.slider)control.classList.add('dashboard-slider-control');
  }else if(v.action.kind==='select'){
   for(const option of v.action.options||[]){const item=document.createElement('option');item.value=option.value;item.textContent=option.label;control.appendChild(item)}
   control.value=String(values.get(v.action.parameter)??v.action.initialValue);control.setAttribute('aria-label',v.action.label);
   if(v.selectValue){control.classList.add('dashboard-select-control');updateSelectVisual(v,control.value,stage)}
  }else{control.type='button';control.textContent=v.action.label}
  control.classList.add('dashboard-control');control.style.left=(v.x/active.width*100)+'%';control.style.top=(v.y/active.height*100)+'%';control.style.width=(v.width/active.width*100)+'%';control.style.height=(v.height/active.height*100)+'%';
  if(v.typeId==='graphics.slider'&&v.slider)updateSliderVisual(v,control.value,stage);
  const commit=value=>{
   if(!window.lazec||typeof window.lazec.setParameter!=='function')return;
   const parameter=v.action.parameter;
   pendingParameterValues.set(parameter,value);
   if(parameterWritesInFlight.has(parameter))return;
   parameterWritesInFlight.add(parameter);
   void(async()=>{
    while(pendingParameterValues.has(parameter)){
     const nextValue=pendingParameterValues.get(parameter);
     pendingParameterValues.delete(parameter);
     try{await window.lazec.setParameter(parameter,nextValue);values.set(parameter,nextValue)}
     catch(error){const status=root.querySelector('.dashboard-status');if(status){status.setAttribute('data-severity','error');status.textContent='Falha ao enviar parâmetro: '+String(error);status.hidden=false}}
    }
    parameterWritesInFlight.delete(parameter)
   })()
  };
  if(v.action.kind==='range')control.addEventListener('input',()=>{if(v.typeId==='graphics.slider'&&v.slider)updateSliderVisual(v,control.value,stage);void commit(Number(control.value))});
  else if(v.action.kind==='select')control.addEventListener('change',()=>{if(v.selectValue)updateSelectVisual(v,control.value,stage);void commit(control.value)});
  else{
   const activate=()=>{const current=values.get(v.action.parameter);let value=v.action.value;if(v.action.mode==='toggle')value=Object.is(current,v.action.value)?v.action.releaseValue:v.action.value;else if(v.action.mode==='increment')value=Math.min(v.action.max??Infinity,Math.max(v.action.min??-Infinity,(Number(current)||0)+v.action.step));void commit(value)};
   if(v.action.mode==='momentary'){control.addEventListener('pointerdown',()=>void commit(v.action.value));control.addEventListener('pointerup',()=>void commit(v.action.releaseValue));control.addEventListener('pointerleave',()=>void commit(v.action.releaseValue))}
   else control.addEventListener('click',activate)
  }
  stage.appendChild(control);
  if(v.action.kind==='range'){const label=document.createElement('span');label.className='dashboard-control-label';label.textContent=v.action.label;label.style.left=(v.x/active.width*100)+'%';label.style.top=(v.y/active.height*100)+'%';label.style.width=(v.width/active.width*100)+'%';stage.appendChild(label)}
 }
 root.appendChild(stage);
}
function updateSliderVisual(v,value,container=root){
 const geometry=v.slider;if(!geometry)return;
 const minimum=Number(v.action?.min??0),maximum=Number(v.action?.max??100),numeric=Number(value);
 const percent=Number.isFinite(numeric)&&maximum!==minimum?Math.max(0,Math.min(1,(numeric-minimum)/(maximum-minimum))):0;
 const visual=Array.from(container.querySelectorAll('[data-dashboard-visual-id]')).find(item=>item.getAttribute('data-dashboard-visual-id')===v.id);
 const fill=visual?.querySelector('.dashboard-slider-fill'),thumb=visual?.querySelector('.dashboard-slider-thumb');
 if(fill)fill.setAttribute('width',String(geometry.fillMaxWidth*percent));
 if(thumb)thumb.setAttribute('x',String(geometry.thumbMinX+geometry.thumbTravel*percent));
}
function updateSelectVisual(v,value,container=root){
 const visual=Array.from(container.querySelectorAll('[data-dashboard-visual-id]')).find(item=>item.getAttribute('data-dashboard-visual-id')===v.id);
 const label=visual?.querySelector('[data-dashboard-select-value]');
 const option=(v.action?.options||[]).find(item=>item.value===String(value));
 if(label)label.textContent=option?.label||String(value);
}
function applyTelemetry(snapshot){
 if(!snapshot||typeof snapshot!=='object')return;
 telemetryMetrics.outputSnapshots++;
 const historyStats=Object.values(snapshot._dashboardHistoryStats||{}).filter(stat=>stat&&typeof stat==='object');
 snapshotFallbackActive=historyStats.some(stat=>stat.snapshotFallback===true);
 const status=root.querySelector('.dashboard-status');
 if(status){if(snapshotFallbackActive){status.setAttribute('data-severity','warning');status.textContent='Histórico temporal indisponível; gráfico atualizado por snapshots do Core.';status.hidden=false}else if(status.getAttribute('data-severity')==='warning'){status.textContent='';status.hidden=true}}
 for(const stat of historyStats){if(!stat||typeof stat!=='object')continue;telemetryMetrics.coreSamplesGenerated+=Number(stat.generated)||0;telemetryMetrics.coreSamplesEvicted+=Number(stat.evicted)||0;telemetryMetrics.coreSamplesCleared+=Number(stat.cleared)||0;telemetryMetrics.coreHistoryClockRewinds+=Number(stat.clockRewinds)||0;telemetryMetrics.coreHistoryExplicitResets+=Number(stat.explicitResets)||0;telemetryMetrics.coreSamplesReceived+=Number(stat.received)||0;telemetryMetrics.samplesInferredDropped+=Number(stat.inferredDropped)||0;if(stat.snapshotFallback)telemetryMetrics.snapshotFallbacks++}
 const now=performance.now()/1000,allSamples=snapshot._dashboardHistory||{};
 for(const p of dashboard.pages)for(const v of p.visuals){
  if(!v.binding)continue;
  const raw=snapshot[v.binding.output],channels=allSamples[v.binding.output],channelSamples=Array.isArray(channels)?channels[v.binding.channel]:undefined;
  const samples=Array.isArray(channelSamples)?channelSamples:[];
  const hasTimestampedHistory=Array.isArray(channelSamples);
  const signal=Array.isArray(raw)?raw[v.binding.channel]:v.binding.channel===0?raw:undefined;
  if(!samples.length&&(typeof signal!=='number'||!Number.isFinite(signal)))continue;
  let history=trends.get(v.id)||[],latestValue=typeof signal==='number'&&Number.isFinite(signal)?signal:undefined;
  const points=samples.length?samples:(hasTimestampedHistory?[]:[[now,signal]]);
  for(const sample of points){
   if(!Array.isArray(sample)||sample.length<2)continue;
   const timestamp=samples.length?Number(sample[0])/1e9:Number(sample[0]);
   const value=Number(sample[1])*v.binding.scale+v.binding.offset;
   if(!Number.isFinite(timestamp)||!Number.isFinite(value))continue;
   const previous=trendLastTimestamp.get(v.id);
   if(previous!==undefined&&timestamp<previous)history=[];
   history.push([timestamp,value]);trendLastTimestamp.set(v.id,timestamp);latestValue=value;
  }
  if(latestValue===undefined)continue;
  const currentTime=history.length?history[history.length-1][0]:now,windowSeconds=Math.max(1,v.trend?.windowSeconds||30);
  history=history.filter(point=>point[0]>=currentTime-windowSeconds*1.5);
  if(history.length>2000)history=history.slice(-2000);
  trends.set(v.id,history);
  if(p.id!==active.id)continue;
  if(v.binding.trend){if(points.length){telemetryMetrics.chartSamplesApplied+=points.length;const layer=Array.from(root.querySelectorAll('[data-dashboard-trend-layer]')).find(e=>e.getAttribute('data-dashboard-trend-layer')===v.id);if(layer)layer.innerHTML=trendMarkup(v,history)}continue}
  const label=Array.from(root.querySelectorAll('[data-dashboard-readout]')).find(e=>e.getAttribute('data-dashboard-readout')===v.id);if(label)label.textContent=latestValue.toFixed(v.binding.decimals)+(v.binding.unit?' '+v.binding.unit:'');
  const meter=Array.from(root.querySelectorAll('[data-dashboard-meter]')).find(e=>e.getAttribute('data-dashboard-meter')===v.id);if(meter){const pct=v.binding.max===v.binding.min?0:Math.max(0,Math.min(1,(latestValue-v.binding.min)/(v.binding.max-v.binding.min)));meter.setAttribute('width',String(Math.max(0,(v.width-16)*pct)))}
 }
}
let polling=false;
let consecutivePollFailures=0;
async function pollTelemetry(){if(polling||!window.lazec||typeof window.lazec.getTelemetry!=='function')return;polling=true;try{applyTelemetry(await window.lazec.getTelemetry());consecutivePollFailures=0;const status=root.querySelector('.dashboard-status');if(status&&!snapshotFallbackActive){status.textContent='';status.hidden=true}}catch(error){consecutivePollFailures++;if(consecutivePollFailures>=3){const status=root.querySelector('.dashboard-status');if(status){status.setAttribute('data-severity','error');status.textContent='Telemetria indisponível: '+String(error);status.hidden=false}}}finally{polling=false}}
render();
window.addEventListener('resize',()=>render());
if(dashboard.pages.some(p=>p.visuals.some(v=>v.binding))){void pollTelemetry();setInterval(pollTelemetry,33)}
})();`;
}

const runtimeStyles = `:root{color-scheme:dark;font-family:Arial,sans-serif;background:#101820;color:#e5edf5}*{box-sizing:border-box}html,body,#dashboard{width:100%;height:100%;margin:0}#dashboard{display:flex;flex-direction:column;min-height:100%;overflow:hidden;background:#101820}.dashboard-pages{display:flex;flex:0 0 auto;gap:.4rem;padding:.5rem;overflow:auto}.dashboard-pages[hidden],.dashboard-status[hidden]{display:none!important}.dashboard-pages button{border:1px solid #455363;border-radius:.3rem;background:#182533;color:#e5edf5;padding:.45rem .75rem;cursor:pointer}.dashboard-pages button[aria-current=true]{border-color:#38bdf8;color:#7dd3fc}.dashboard-stage{position:relative;flex:0 0 auto;margin:auto;overflow:hidden}.dashboard-canvas{display:block;width:100%;height:100%}.dashboard-control{position:absolute;opacity:.01;cursor:pointer}.dashboard-control[type=range]{opacity:.78;accent-color:#38bdf8;background:transparent}.dashboard-slider-control{appearance:none!important;-webkit-appearance:none!important;opacity:0!important;padding:0!important;margin:0!important;background:transparent!important;cursor:pointer}#dashboard .dashboard-slider-control:focus-visible{opacity:0!important;outline:3px solid #38bdf8!important}.dashboard-select-control{z-index:2;opacity:0!important;padding:0!important;border:0!important;background:transparent!important;color:transparent!important;cursor:pointer}.dashboard-slider-authored-thumb{visibility:hidden}.dashboard-control:is(select){z-index:2;opacity:.96;padding:2px 6px;border:1px solid #64748b;border-radius:4px;background:#f8fafc;color:#0f172a;font:inherit}.dashboard-control:focus-visible{opacity:.95;outline:3px solid #38bdf8;background:#fff;color:#111}.dashboard-control-label{display:none;position:absolute;z-index:2;overflow:hidden;padding:2px 4px;color:#e5edf5;font-size:12px;line-height:16px;pointer-events:none;text-overflow:ellipsis;white-space:nowrap}.dashboard-status{flex:0 0 auto;padding:0 .5rem;color:#fca5a5;font-size:.9rem}.dashboard-status[data-severity=warning]{position:fixed;left:0;right:0;bottom:0;z-index:50;padding:.45rem .75rem;background:rgba(120,53,15,.94);color:#fef3c7;text-align:center}`;

function xmlAttribute(value: string): string { return value.replace(/&/g, "&amp;").replace(/"/g, "&quot;").replace(/</g, "&lt;").replace(/>/g, "&gt;"); }

function xmlText(value: string): string { return value.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;"); }

function markDashboardSliderArtwork(symbol: string): { symbol: string; geometry: NonNullable<RuntimeVisual["slider"]> } | undefined {
  const hitMarker = symbol.indexOf('class="slider-thumb-hit"');
  if (hitMarker < 0) return undefined;
  const hitRectStart = symbol.lastIndexOf("<rect", hitMarker);
  const thumbRectStart = symbol.lastIndexOf("<rect", hitRectStart - 1);
  const fillColor = symbol.indexOf('fill="#cbd5e1"');
  const fillRectStart = fillColor < 0 ? -1 : symbol.lastIndexOf("<rect", fillColor);
  const trackColor = symbol.indexOf('stroke="#64748b"');
  const trackRectStart = trackColor < 0 ? -1 : symbol.lastIndexOf("<rect", trackColor);
  if (thumbRectStart < 0 || fillRectStart < 0 || trackRectStart < 0) return undefined;
  const thumbEnd = symbol.indexOf(">", thumbRectStart);
  const fillEnd = symbol.indexOf(">", fillRectStart);
  const trackEnd = symbol.indexOf(">", trackRectStart);
  if (thumbEnd < 0 || fillEnd < 0 || trackEnd < 0) return undefined;
  const thumbTag = symbol.slice(thumbRectStart, thumbEnd + 1);
  const fillTag = symbol.slice(fillRectStart, fillEnd + 1);
  const trackTag = symbol.slice(trackRectStart, trackEnd + 1);
  const readAttribute = (tag: string, name: string): number | undefined => {
    const value = tag.match(new RegExp(`\\b${name}="([0-9.+-]+)"`))?.[1];
    const parsed = value === undefined ? NaN : Number(value);
    return Number.isFinite(parsed) ? parsed : undefined;
  };
  const fillX = readAttribute(fillTag, "x");
  const trackWidth = readAttribute(trackTag, "width");
  const trackX = readAttribute(trackTag, "x");
  const thumbX = readAttribute(thumbTag, "x");
  if (fillX === undefined || trackWidth === undefined || trackX === undefined || thumbX === undefined) return undefined;
  const travel = Math.max(0, trackWidth - (fillX - trackX) - 4);
  if (travel <= 0) return undefined;
  const addClass = (tag: string, name: string) => tag.replace("<rect", `<rect class="${name}"`);
  const marked = symbol
    .slice(0, trackRectStart)
    + symbol.slice(trackRectStart, fillRectStart)
    + addClass(fillTag, "dashboard-slider-fill")
    + symbol.slice(fillEnd + 1, thumbRectStart)
    + addClass(thumbTag, "dashboard-slider-thumb dashboard-slider-authored-thumb")
    + symbol.slice(thumbEnd + 1);
  return {
    symbol: marked,
    geometry: { fillMaxWidth: travel, thumbMinX: thumbX, thumbTravel: travel },
  };
}

function markDashboardSelectValue(symbol: string, elementId: string): string | undefined {
  const tags = [...symbol.matchAll(/<text\b[^>]*>/g)];
  const last = tags.at(-1);
  if (!last || last.index === undefined) return undefined;
  return symbol.slice(0, last.index) + last[0].replace("<text", `<text data-dashboard-select-value="${xmlAttribute(elementId)}"`) + symbol.slice(last.index + last[0].length);
}

function assertSafeSvgFragment(svg: string, elementId: string): void {
  if (/<\s*(?:script|foreignObject|iframe|object|embed)\b/i.test(svg) || /\son[a-z]+\s*=/i.test(svg) || /(?:href|src)\s*=\s*["']\s*(?:javascript:|https?:)/i.test(svg)) {
    throw new Error(`Dashboard visual ${elementId} contains unsafe SVG content.`);
  }
}

function valueSchema(value: unknown, target: ProjectDocument["components"][number], property: string, catalogEntry?: WebviewComponentCatalogEntry, actionMinimum?: number, actionMaximum?: number): DashboardParameterBinding["schema"] {
  const schema = catalogEntry?.propertySchema?.find((entry: PropertySchemaEntry) => entry.id === property);
  if (typeof value === "boolean") return { type: "boolean" };
  if (typeof value === "number") {
    const minimums = [schema?.min, actionMinimum].filter((entry): entry is number => entry !== undefined);
    const maximums = [schema?.max, actionMaximum].filter((entry): entry is number => entry !== undefined);
    const minimum = minimums.length ? Math.max(...minimums) : undefined;
    const maximum = maximums.length ? Math.min(...maximums) : undefined;
    if (minimum !== undefined && maximum !== undefined && minimum > maximum) throw new Error(`Dashboard action bounds do not overlap the property range for ${target.id}.${property}.`);
    return { type: "number", ...(minimum !== undefined ? { minimum } : {}), ...(maximum !== undefined ? { maximum } : {}) };
  }
  if (typeof value === "string") {
    const values = schema?.options?.map((option) => option.value);
    return { type: "string", maxLength: 256, ...(values?.length ? { values } : {}) };
  }
  throw new Error(`Dashboard action property ${property} on ${target.id} has an unsupported value type.`);
}

function stringProperty(value: unknown): string { return typeof value === "string" ? value.trim() : ""; }
function finiteProperty(value: unknown): number | undefined { const number = typeof value === "number" ? value : Number(value); return Number.isFinite(number) ? number : undefined; }
function scalarProperty(value: unknown, fallback: unknown): string | number | boolean {
  if (typeof value === "string" || typeof value === "number" || typeof value === "boolean") return value;
  if (typeof fallback === "string" || typeof fallback === "number" || typeof fallback === "boolean") return fallback;
  return 0;
}
