import * as vscode from "vscode";
import { componentManager, ComponentPreferences, DEFAULT_HIDDEN_COMPONENTS } from "../../catalog/componentManager";
import { readLibraryCatalog, refreshUnifiedCatalogState, registerCatalogFileCommand } from "../../catalog/catalogCommands";
import { state } from "../../state";
import { WORKSPACE_SECTION_ORDER, workspaceSectionForCatalogEntry, WorkspaceSection } from "../webview/workspace";

type Options = Parameters<typeof refreshUnifiedCatalogState>[1];
const SECTION_LABELS: Record<WorkspaceSection, string> = { analog: "Analógico", digital: "Digital", control: "Controle", misc: "Miscelâneos" };
let current: vscode.WebviewPanel | undefined;

export function openComponentSettings(context: vscode.ExtensionContext, options: Options): void {
  if (current) { current.reveal(); return; }
  const manager = componentManager();
  if (!manager) throw new Error("Gerenciador de componentes não inicializado.");
  const panel = vscode.window.createWebviewPanel("lasecsimul.componentSettings", "LasecSimul — Configurações", vscode.ViewColumn.Active,
    { enableScripts: true, retainContextWhenHidden: true, localResourceRoots: [] });
  current = panel;
  let busy = false;
  const snapshot = () => {
    const library = readLibraryCatalog(context.extensionPath);
    const entries = new Map([...library.unifiedCatalog.catalog, ...library.resolved.map((r) => r.entry)].map((e) => [e.typeId, e]));
    return { preferences: manager.preferences, sections: SECTION_LABELS,
      items: [...entries.values()].filter((e) => !e.hidden && !e.paletteActionCommand).map((e) => {
        const choice = manager.preferences.components[e.typeId];
        return { id: e.typeId, label: e.label, section: choice?.section ?? workspaceSectionForCatalogEntry(e),
          folderPath: choice?.folderPath ?? e.folderPath ?? [e.category],
          installed: choice?.installed !== false, removable: manager.canUninstall(e.typeId),
          visible: choice?.visible ?? !(e.paletteHidden || DEFAULT_HIDDEN_COMPONENTS.has(e.typeId)),
          origin: manager.packages[e.typeId]?.source.removable === false ? "Incluído no LasecSimul" : manager.packages[e.typeId] ? "Componente próprio" : "Núcleo",
          dependencies: manager.packages[e.typeId]?.dependencies ?? [],
        };
      }).sort((a, b) => a.label.localeCompare(b.label, "pt-BR")),
    };
  };
  const send = async (notice = "", error = false) => panel.webview.postMessage({ type: "state", ...snapshot(), notice, error });
  panel.onDidDispose(() => { current = undefined; }, undefined, context.subscriptions);
  panel.webview.onDidReceiveMessage(async (message: { type?: string; preferences?: ComponentPreferences; section?: WorkspaceSection; folder?: string }) => {
    if (message.type === "ready") { await send(); return; }
    if (message.type === "help") { await vscode.commands.executeCommand("lasecsimul.openHelp", "guide.component-manager"); return; }
    if (message.type === "general") { await vscode.commands.executeCommand("workbench.action.openSettings", "@ext:josuemoraisgh.lasecsimul"); return; }
    if (busy) return;
    busy = true;
    try {
      if (message.type !== "apply" && message.type !== "import") return;
      if (state.simulationStatus === "running" || state.simulationStatus === "paused") throw new Error("Pare a simulação antes de alterar os componentes.");
      if (!message.preferences) throw new Error("Configurações ausentes.");
      await state.catalogReadyPromise;
      const inUse = new Set<string>();
      const seen = new WeakSet<object>();
      const collectTypes = (value: unknown): void => {
        if (!value || typeof value !== "object" || seen.has(value)) return;
        seen.add(value);
        const record = value as Record<string, unknown>;
        if (typeof record.typeId === "string") inUse.add(record.typeId);
        for (const child of Object.values(record)) collectTypes(child);
      };
      // Include embedded subsystem definitions and the outer circuit while editing a board.
      collectTypes(state.schematicState.components);
      collectTypes(state.schematicState.subsystems);
      for (const session of state.subcircuitEditingStack) {
        collectTypes(session.outerSchematicState.components);
        collectTypes(session.outerSchematicState.subsystems);
      }
      const result = manager.apply(message.preferences, inUse);
      if (message.type === "import") {
        const section = WORKSPACE_SECTION_ORDER.includes(message.section as WorkspaceSection) ? message.section! : "misc";
        const folderPath = (message.folder ?? "Externos").split("/").map((s) => s.trim()).filter(Boolean);
        if (!folderPath.length || folderPath.some((s) => s === "." || s === ".." || /[\\\x00-\x1f]/.test(s))) throw new Error("Informe uma pasta válida para o componente.");
        await registerCatalogFileCommand(options, { section, folderPath });
      }
      await refreshUnifiedCatalogState(true, options);
      let notice = result.retainedDependencies.length
        ? `Configurações aplicadas. Componentes necessários para outros dispositivos ou para o circuito aberto foram mantidos instalados: ${result.retainedDependencies.map((id) => manager.packages[id]?.entry.label ?? id).join(", ")}.`
        : "Configurações aplicadas. A paleta já foi atualizada.";
      if (result.pendingFiles) notice += ` ${result.pendingFiles} arquivo(s) em uso serão removidos ao recarregar a janela do VS Code.`;
      await send(notice);
    } catch (err) {
      await send(err instanceof Error ? err.message : String(err), true);
    } finally { busy = false; }
  }, undefined, context.subscriptions);
  panel.webview.html = componentSettingsHtml();
}

export function componentSettingsHtml(): string {
  const nonce = String(Date.now());
  return `<!doctype html><html lang="pt-BR"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
  <meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'; script-src 'nonce-${nonce}';">
  <title>Configurações de componentes</title><style>
  :root{color-scheme:light dark}body{font:13px var(--vscode-font-family);color:var(--vscode-foreground);background:var(--vscode-editor-background);margin:0;padding:24px;max-width:1300px}h1{font-size:24px;margin:0 0 8px}h2{font-size:17px}p{line-height:1.5}.muted,small{color:var(--vscode-descriptionForeground)}button,input,select{font:inherit;color:var(--vscode-input-foreground);background:var(--vscode-input-background);border:1px solid var(--vscode-input-border, #777);border-radius:4px;padding:7px}button{cursor:pointer}button.primary{background:var(--vscode-button-background);color:var(--vscode-button-foreground)}button:disabled{opacity:.5;cursor:wait}input[type=checkbox]{accent-color:var(--vscode-focusBorder)}.top{display:flex;justify-content:space-between;gap:16px;align-items:center}.sections{display:grid;grid-template-columns:repeat(auto-fit,minmax(170px,1fr));gap:12px;margin:20px 0}.card{border:1px solid var(--vscode-panel-border,#777);padding:16px;border-radius:6px}.card label{font-size:15px;display:flex;gap:8px;align-items:center}.card small{display:block;margin-top:10px}.toolbar{display:flex;flex-wrap:wrap;gap:8px;margin:16px 0;align-items:center}#query{flex:1;min-width:180px}table{width:100%;border-collapse:collapse}th,td{border-bottom:1px solid var(--vscode-panel-border,#555);padding:10px;text-align:left}th{position:sticky;top:0;background:var(--vscode-editor-background)}td:first-child{min-width:190px}td small{display:block;margin-top:4px}td input[type=text]{width:90%;min-width:130px}#notice{padding:12px 0;min-height:20px;white-space:pre-wrap}#notice.error{color:var(--vscode-errorForeground)}.footer{position:sticky;bottom:0;background:var(--vscode-editor-background);padding:16px 0;display:flex;gap:16px;align-items:center}.scroll{overflow:auto}details{margin:20px 0}summary{cursor:pointer;font-weight:600}.import{display:flex;flex-wrap:wrap;gap:8px;padding:14px 0}#empty{padding:20px}input:focus,select:focus,button:focus{outline:1px solid var(--vscode-focusBorder)}
  </style></head><body>
  <div class="top"><div><h1>Componentes e instalação</h1><p class="muted">Escolha as áreas de trabalho, os dispositivos e a organização da sua biblioteca.</p></div><div><button id="help">Ajuda do gerenciador</button> <button id="general">Outras configurações</button></div></div>
  <div id="sections" class="sections"></div>
  <p class="muted">Desmarcar uma área oculta sua aba e seleciona a desinstalação dos seus componentes opcionais. Os itens do núcleo permanecem instalados. Dependências necessárias e componentes do circuito aberto são preservados.</p>
  <details><summary>Adicionar componente próprio</summary><p>Importe um arquivo .lsdevice ou .lssubcircuit com suas dependências. Escolha uma pasta existente ou digite um novo caminho, como Sensores/Meus sensores.</p><div class="import"><select id="import-section" aria-label="Área do novo componente"></select><input id="import-folder" type="text" list="folders" value="Externos" aria-label="Pasta do novo componente"><button id="import">Escolher arquivo e adicionar…</button></div></details>
  <div class="toolbar"><input id="query" type="search" placeholder="Buscar componente, pasta ou identificador" aria-label="Buscar componente"><select id="filter" aria-label="Filtrar por área"><option value="">Todas as áreas</option></select><button id="show-all">Mostrar resultados</button><button id="hide-all">Ocultar resultados</button><button id="install-all">Instalar opcionais da lista</button><button id="uninstall-all">Desinstalar opcionais da lista</button></div>
  <datalist id="folders"></datalist><div class="scroll"><table><thead><tr><th>Componente</th><th>Instalado</th><th>Visível</th><th>Área</th><th>Pasta</th></tr></thead><tbody id="items"></tbody></table><p id="empty" hidden>Nenhum componente encontrado.</p></div>
  <div class="footer"><button id="apply" class="primary">Aplicar alterações</button><span id="summary" class="muted"></span></div><div id="notice" role="status" aria-live="polite"></div>
  <script nonce="${nonce}">
  const vscode=acquireVsCodeApi();let data;let preferences;let dirty=false;let busy=false;
  const $=id=>document.getElementById(id);
  const el=(tag,text)=>{const n=document.createElement(tag);if(text!==undefined)n.textContent=text;return n};
  const choice=item=>preferences.components[item.id]||(preferences.components[item.id]={});
  const installed=item=>!item.removable||choice(item).installed!==false;
  const visible=item=>choice(item).visible===undefined?item.visible:choice(item).visible;
  const section=item=>choice(item).section||item.section;
  const folder=item=>choice(item).folderPath||item.folderPath;
  function changed(){dirty=true;$('summary').textContent='Alterações ainda não aplicadas';}
  function options(select,value){for(const [id,label]of Object.entries(data.sections)){const o=el('option',label);o.value=id;select.append(o)}select.value=value;}
  function matches(){const q=$('query').value.toLocaleLowerCase();const area=$('filter').value;return data.items.filter(item=>(!area||section(item)===area)&&(!q||(item.label+' '+item.id+' '+folder(item).join('/')).toLocaleLowerCase().includes(q)));}
  function checkbox(checked,label,onChange,disabled=false){const box=el('input');box.type='checkbox';box.checked=checked;box.disabled=disabled;box.setAttribute('aria-label',label);box.onchange=()=>{onChange(box.checked);changed();};return box;}
  function renderRows(){const root=$('items');root.replaceChildren();const items=matches();$('empty').hidden=items.length>0;
    for(const item of items){const row=el('tr'),name=el('td');name.append(el('strong',item.label),el('small',item.origin));row.append(name);
      const install=el('td');if(item.removable)install.append(checkbox(installed(item),'Instalar '+item.label,on=>{choice(item).installed=on;renderRows()}));else install.append(el('span','Sempre instalado'));row.append(install);
      const show=el('td');show.append(checkbox(visible(item),'Mostrar '+item.label,on=>{choice(item).visible=on},!installed(item)));row.append(show);
      const area=el('td'),select=el('select');select.setAttribute('aria-label','Área de '+item.label);options(select,section(item));select.onchange=()=>{choice(item).section=select.value;changed();};area.append(select);row.append(area);
      const location=el('td'),input=el('input');input.type='text';input.value=folder(item).join('/');input.setAttribute('list','folders');input.setAttribute('aria-label','Pasta de '+item.label);input.onchange=()=>{const parts=input.value.split('/').map(s=>s.trim()).filter(Boolean);if(!parts.length){input.value=folder(item).join('/');return;}choice(item).folderPath=parts;changed();};location.append(input);row.append(location);root.append(row);
    }
  }
  function render(){const root=$('sections');root.replaceChildren();for(const [id,label]of Object.entries(data.sections)){const card=el('div');card.className='card';const line=el('label');line.append(checkbox(preferences.sections.includes(id),'Habilitar área '+label,on=>{
      preferences.sections=Object.keys(data.sections).filter(s=>s===id?on:preferences.sections.includes(s));
      for(const item of data.items.filter(i=>section(i)===id)){if(item.removable)choice(item).installed=on;}
      renderRows();
    }),el('span',label));card.append(line,el('small',data.items.filter(i=>section(i)===id).length+' componentes disponíveis'));root.append(card);}
    const known=new Set(data.items.map(i=>folder(i).join('/')));$('folders').replaceChildren(...[...known].sort().map(s=>{const o=el('option');o.value=s;return o}));renderRows();
  }
  function submit(type){if(busy||!data)return;document.activeElement?.blur();busy=true;$('apply').disabled=true;$('import').disabled=true;$('notice').textContent='Aplicando…';vscode.postMessage({type,preferences,section:$('import-section').value,folder:$('import-folder').value});}
  window.addEventListener('message',event=>{const message=event.data;if(message.type!=='state')return;data=message;preferences=JSON.parse(JSON.stringify(data.preferences));busy=false;dirty=false;$('apply').disabled=false;$('import').disabled=false;$('notice').textContent=message.notice||'';$('notice').className=message.error?'error':'';$('summary').textContent=data.items.length+' componentes';
    const selected=$('filter').value;$('filter').replaceChildren(el('option','Todas as áreas'));$('filter').firstChild.value='';options($('filter'),selected);const importSelected=$('import-section').value||'misc';$('import-section').replaceChildren();options($('import-section'),importSelected);render();
  });
  $('query').oninput=renderRows;$('filter').onchange=renderRows;$('apply').onclick=()=>submit('apply');$('import').onclick=()=>submit('import');$('general').onclick=()=>vscode.postMessage({type:'general'});
  $('help').onclick=()=>vscode.postMessage({type:'help'});
  for(const [id,key,value]of [['show-all','visible',true],['hide-all','visible',false],['install-all','installed',true],['uninstall-all','installed',false]])$(id).onclick=()=>{for(const item of matches())if(key!=='installed'||item.removable)choice(item)[key]=value;changed();renderRows();};
  vscode.postMessage({type:'ready'});
  </script></body></html>`;
}
