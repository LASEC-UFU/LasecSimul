import { labEmbedBundle } from "../visual/labEmbedBundle";
import { isProcessActivity, validateCalculusLab, type LabActivity, type ProcessActivity } from "../ui/webview/lab/activity";
import { PLANTS } from "../ui/webview/lab/plants";
import type { DashboardPackageAsset } from "./DashboardPackageExporter";

export interface CalculusLabProcessBinding {
  activityId: string;
  kind: ProcessActivity["kind"];
  componentId: string;
  componentTypeId: string;
  periodNs: number;
  series: Array<{ id: string; localId: string; port: string; unit: string; interpolation: string }>;
  parameters: Array<{
    id: string; localId: string; property: string; propertyNames: string[];
    minimum: number; maximum: number; step: number; policy: "live" | "stop-required";
    writeKind: "direct" | "first-order-gain" | "first-order-tau" | "first-order-initial";
  }>;
  initialValues: Record<string, number>;
}

export interface CalculusLabDashboardRuntime {
  runtimeJs: Buffer;
  runtimeCss: Buffer;
  assets: DashboardPackageAsset[];
  processBindings: CalculusLabProcessBinding[];
}

/** Packages the validated, read-only Lab activities using the same views as the VS Code host. */
export function buildCalculusLabDashboardRuntime(
  extensionPath: string,
  activities: readonly LabActivity[],
): CalculusLabDashboardRuntime {
  if (!activities.length || activities.length > 128) throw new Error("The Calculus Lab must contain between 1 and 128 activities.");
  const validated = validateCalculusLab({ schemaVersion: 1, activities: [...activities] });
  if (!validated) throw new Error("The Calculus Lab definition is invalid.");
  const processBindings: CalculusLabProcessBinding[] = validated.activities.filter(isProcessActivity).map((activity) => {
    if (!activity.plantComponentId) {
      throw new Error(`Activity \"${activity.title}\" is not linked to an embedded process plant in the project.`);
    }
    const spec = PLANTS[activity.kind];
    return {
      activityId: activity.id,
      kind: activity.kind,
      componentId: activity.plantComponentId,
      componentTypeId: PLANTS[activity.kind].typeId,
      periodNs: spec.periodNs,
      series: spec.series.map(({ id, localId, port, unit, interpolation }) => ({ id, localId, port, unit, interpolation })),
      parameters: spec.parameters.map((parameter) => ({
        id: parameter.id,
        localId: parameter.localId,
        property: parameter.property,
        propertyNames: [...(parameter.propertyNames ?? [parameter.property])],
        minimum: parameter.min,
        maximum: parameter.max,
        step: parameter.step,
        policy: parameter.policy,
        writeKind: activity.kind === "firstOrder" && parameter.id === "K" ? "first-order-gain"
          : activity.kind === "firstOrder" && parameter.id === "tau" ? "first-order-tau"
            : activity.kind === "firstOrder" && parameter.id === "y0" ? "first-order-initial"
              : "direct",
      })),
      initialValues: { ...activity.parameters },
    };
  });
  const bundle = labEmbedBundle(extensionPath);
  if (!bundle) throw new Error("The Calculus Lab bundle is missing. Run npm run compile first.");
  const activityJson = JSON.stringify(validated).replace(/</g, "\\u003c");
  const processJson = JSON.stringify(processBindings).replace(/</g, "\\u003c");
  const loader = `(function(){var d=new Map(),c=new Map();self.define=function(n,deps,f){d.set(n,{deps:deps,f:f})};self.__labRequire=function r(n){var m=c.get(n);if(m)return m.exports;var e=d.get(n);if(!e)throw new Error('missing Lab module: '+n);m={exports:{}};c.set(n,m);e.f.apply(null,e.deps.map(function(x){return x==='require'?r:x==='exports'?m.exports:r(x)}));return m.exports}})();`;
  const bootstrap = `document.body.innerHTML='<div id="lab"></div>';document.body.classList.add('lab-embedded','presentation');` +
    `window.__LAB_EMBED__={elementId:'lazec-slideflow-lab',presentation:true};${loader}` +
    `var activities=${activityJson},processes=${processJson},byActivity=new Map(processes.map(function(p){return[p.activityId,p]})),activeProcess=null,pollBusy=false;` +
    `var send=function(data){window.postMessage(data,'*')},host=function(message){if(!window.lazec||!window.lazec.lab)throw new Error('Lab host bridge unavailable');return window.lazec.lab.request(message)};` +
    `window.addEventListener('message',function(e){var m=e.data;if(!m)return;if(m.__labEmbed==='lazec-slideflow-lab'&&m.message){var x=m.message;` +
    `if(x.type==='labReady'){send({version:1,type:'labInit',locale:'pt-BR',lab:activities,mode:'student',activeId:activities.activities[0].id,saved:true});send({version:1,type:'labProject',components:[],findings:[]});send({version:1,type:'labHistory',canUndo:false,canRedo:false});return}` +
    `if(x.type==='labActivate'){activeProcess=byActivity.get(x.activity.id)||null;if(activeProcess){send({version:1,type:'labPlant',activityId:x.activity.id,status:{state:'bound',componentId:activeProcess.componentId,label:activeProcess.kind}});send({version:1,type:'labRunState',status:window.__labRunStatus||'stopped'});Object.keys(activeProcess.initialValues).forEach(function(id){send({version:1,type:'labParameter',activityId:x.activity.id,id:id,value:activeProcess.initialValues[id]})})}return}` +
    `if(x.type==='labRun'||x.type==='labPause'||x.type==='labRestart'||x.type==='labSetParameter'){var p=byActivity.get(activeProcess&&activeProcess.activityId);if(!p)return;var op=x.type==='labRun'?'run':x.type==='labPause'?'pause':x.type==='labRestart'?'restart':'setParameter';host({operation:op,activityId:p.activityId,id:x.id,value:x.value,parameters:x.parameters}).then(function(r){if(x.type==='labRun'){window.__labRunStatus='running';send({version:1,type:'labRunState',status:'running'})}else if(x.type==='labPause'){window.__labRunStatus='paused';send({version:1,type:'labRunState',status:'paused'})}else if(x.type==='labRestart'){window.__labRunStatus='stopped';send({version:1,type:'labRunState',status:'stopped'});Object.keys(x.parameters||{}).forEach(function(id){send({version:1,type:'labParameter',activityId:p.activityId,id:id,value:x.parameters[id]})})}else send({version:1,type:'labParameter',activityId:p.activityId,id:x.id,value:x.value,appliedAtNs:r&&r.appliedAtNs})}).catch(function(err){if(x.type==='labSetParameter')send({version:1,type:'labParameterRejected',activityId:p.activityId,id:x.id,value:x.value,reason:String(err&&err.message||err)});else send({version:1,type:'labPlant',activityId:p.activityId,status:{state:'error',message:String(err&&err.message||err)}})});return}` +
    `return}});setInterval(function(){if(!activeProcess||pollBusy)return;pollBusy=true;host({operation:'drain',activityId:activeProcess.activityId}).then(function(delta){if(delta)send({version:1,type:'labSeries',activityId:activeProcess.activityId,delta:delta})}).catch(function(){}).finally(function(){pollBusy=false})},100);` +
    `var s=document.createElement('script');s.src='runtime/lab-embed.js';s.onload=function(){__labRequire('ui/main')};document.head.appendChild(s);`;
  return {
    runtimeJs: Buffer.from(bootstrap, "utf8"),
    runtimeCss: Buffer.from(`${bundle.style}\nbody.lab-embedded .lab-header{display:flex}body.lab-embedded #labHeaderTools{display:none}\n`, "utf8"),
    assets: [{ path: "runtime/lab-embed.js", mediaType: "text/javascript", bytes: Buffer.from(bundle.script, "utf8") }],
    processBindings,
  };
}
