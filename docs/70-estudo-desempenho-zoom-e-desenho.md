# 70 — Zoom lento e custo de desenho do esquemático: estudo medido (2026-12-10)

**Classificação:** diagnóstico medido + proposta **[P]**. **Etapas 1 e 2 implementadas e medidas em
2026-12-11: ver §9.** As seções 1 a 8 são o estudo como foi feito, antes do código.

**Pedido:** o zoom do esquemático (aumentar e diminuir com a roda) fica muito lento, principalmente com a
simulação rodando. Estudar a fundo, mesmo que a solução seja de grande impacto ou troque toda a parte de vista.
Fazem parte do pedido:
- o desenho por camadas: camadas que não mudam e uma camada redesenhada;
- a opção de desligar a animação dos fios em computadores lentos.

Ao longo do estudo, o pedido ficou mais preciso:
- o projeto em que o problema foi visto é o `II2P13_LD301_Controle_Nivel_Tres_Elementos`;
- o zoom precisa ficar bom **já com a simulação parada**;
- a solução tem de ser rápida **no servidor das bancadas (thin clients por RDP)** e nos **notebooks antigos
  dos alunos**, que são quem reclama.

## 1. Resumo

1. **Nas bancadas, o zoom nunca passa de ~32 quadros/s.**
   - Numa sessão RDP, o Windows compõe a tela a cada 31,3 ms (medido no trace: o Chromium recebe um quadro
     exatamente a cada 31,3 ms).
   - Lá, o que separa um zoom bom de um ruim é:
     - quanta **CPU do servidor** cada aluno gasta, porque ela é dividida entre as bancadas;
     - se a tela **acompanha a mão** ou fica para trás.
2. **No II2P13, o zoom é pesado mesmo parado, por causa de dois conteúdos, não do número de componentes**
   (são 101).
   - **Fotos vetorizadas.** As imagens do LD301 (×3), do FY301 e do CLP são fotos convertidas em vetor pelo
     VTracer: 6 173, 3 170 e 10 366 curvas, embutidas como SVG. O Chromium desenha de novo essas ~32 mil curvas
     a cada passo do zoom.
   - **Preenchimento de tijolos da caldeira.** É um `<pattern>` de SVG, e o Chromium o refaz a cada escala
     nova.
   - Com os dois trocados por bitmap, o zoom parado cai de **1,91 para 0,32 núcleo** de CPU, **6×** menos
     (§4.1).
3. **As fotos vetorizadas também explicam o servidor sobrecarregado.**
   - Com a simulação rodando, o painel do LD301 é refeito 20 vezes por segundo, e a foto junto.
   - No WARP (o modo de pintura das bancadas), uma única sessão com o II2P13 rodando, **sem ninguém tocar em
     nada**, ocupa **11 núcleos**. Só trocar as fotos por PNG leva isso a **2,8**.
   - O servidor tem 32 threads. Numa conta linear, três alunos com esse projeto rodando bastam para esgotá-lo
     hoje.
4. **O WARP continua caro mesmo depois das fotos.**
   - Com as fotos em PNG, ainda custa **2,5** núcleos no zoom parado e **2,8** rodando sem gesto.
   - A pintura por software, com o VS Code sem aceleração de hardware, custa **1,1** e **0,9**.
   - É uma configuração das bancadas, não código (§6, etapa 1).
5. **Notebook antigo (aproximação: o VS Code preso em 2 núcleos).**
   - Hoje, os 180 passos de roda levam **8,3 s** em vez de ~5,7 s: a tela fica até 2,5 s atrás da mão.
   - Com fotos e tijolos em bitmap, levam **5,9 s**: a tela acompanha.
6. **Rodando, o resto do custo é a reconstrução de símbolos a 20 Hz**, que já aparecia na placa de orifício
   do LD301 (§4.3 a §4.8):
   - a Webview refaz por `innerHTML` o SVG de todo símbolo que tem leitura, mesmo sem mudança;
   - o zoom não suspende esses redesenhos.
7. **Recomendação** (§7):
   - **Etapa 1 (dias):** fotos vetorizadas viram bitmap; bancadas sem aceleração de hardware; redesenhar só o
     que mudou; zoom conta como gesto; modo leve.
   - **Etapa 2 (semanas):** o desenho por camadas pedido. O corpo fixo de cada símbolo vira um **bitmap**
     guardado por nível de zoom, e só as partes vivas continuam em SVG. É o que resolve qualquer desenho pesado
     feito pelo próprio usuário, como os tijolos da caldeira.
   - **Etapa 3 (meses):** vista nova em canvas, só se as etapas 1 e 2 não bastarem.

## 2. Como foi medido

### 2.1 Bancada

[`extension/test/e2e/measure-zoom-performance.cjs`](../extension/test/e2e/measure-zoom-performance.cjs):
- abre o VS Code 1.128 real com a extensão e o projeto;
- dá zoom com a roda pelo protocolo de depuração: 3 ciclos de 30 passos de aproximar e 30 de afastar, um
  passo a cada 16 ms, ×1,06 por passo;
- grava:
  - o trace do Chromium;
  - contadores dentro da Webview;
  - o tempo de CPU de cada processo (renderer, GPU, Core, QEMU), somado em núcleos;
- mede a fase **parada** e a **rodando**. Rodando, mede também 3 s **sem gesto**, que é o custo de fundo da
  simulação.

O resumo em tabela é feito por [`summarize-zoom-performance.cjs`](../extension/test/e2e/summarize-zoom-performance.cjs).

### 2.2 Modos de pintura

A opção `gpuMode` foi adicionada ao lançador [`wire-lab.cjs`](../extension/test/e2e/wire-lab.cjs):
- `off` = `--disable-gpu`: composição e rasterização por software;
- `warp` = `--use-angle=d3d11-warp`;
- `hardware` = a GTX 1650 do servidor.

**O modo `warp` é o das bancadas.** Numa sessão RDP deste servidor, o processo de GPU do VS Code carrega
`D3D10Warp.dll` e nenhum driver NVIDIA. O do console carrega `nvwgf2umx.dll`. A política "usar adaptador de
hardware em sessões RDP" (`bEnumerateHWBeforeSW`) não está definida.

### 2.3 Notebook antigo

A opção `--cpus=N` prende o VS Code de teste, e tudo o que ele abre depois, em N núcleos físicos distintos.
Os filhos herdam a afinidade no Windows.

**É só uma aproximação.** Cada núcleo do Ryzen 5950X é cerca de duas vezes mais rápido que o de um notebook
de 2015–2018, e a tela da sessão RDP fica em 32 Hz. Um notebook real deve ficar **pior** que os números de
2 núcleos.

### 2.4 Sessão e teto de quadros

- As medições do II2P13 (§4.1 e §4.2) foram feitas **numa sessão RDP**, a mesma condição das bancadas. Nela,
  o teto é 32 quadros/s, e roda→tela p95 não desce de ~62 ms (dois quadros).
- As da placa de orifício, do display e do circuito grande (§4.3 a §4.8) foram feitas no **console**, a
  60 Hz.
- Nas tabelas do RDP, quadros/s quase não discrimina. Os números que contam são:
  - CPU;
  - ack da roda p95 (quanto a roda espera para ser aceita);
  - a **duração do gesto**: com a máquina folgada são ~5,7 s; acima disso, a tela ficou para trás da mão.

### 2.5 Cenas

Todas são cópias, porque a extensão regrava o projeto ao abrir.
- **`II2P13_Grupo_A.lsproj`**, do projeto do problema. Tem:
  - 101 componentes e 96 fios;
  - a caldeira como subsistema local;
  - 3 LD301, 1 FY301, 4 modems HART, 4 amperímetros, 40 túneis, 4 molduras, o CLP;
  - 2 149 elementos no canvas.
- `trm/ld301/placa_orificio_ld301.lsproj`: LD301 em modo placa, osciloscópio, modem HART, amperímetro e
  planta; 752 elementos.
- O ESP32 + SSD1306 do `II1P04_GPIO_Debug` (`display.lsproj`).
- Um circuito sintético de 242 componentes e 201 fios: 40 células fonte–resistor–LED–sonda, mais relógio e
  osciloscópio.

### 2.6 Variantes

São experimentos injetados na página, sem mudar o código.

| Variante | O que faz |
|---|---|
| `bitmapImages` | troca cada `<image>` SVG por um PNG de até 512 px no maior lado, desenhado uma vez |
| `noPattern` | preenchimentos `url(#…)` (os tijolos) viram cor sólida |
| `patternTile` | mantém o `<pattern>`, mas o ladrilho vira PNG |
| `hitLayerOnly` | todos os elementos continuam no lugar, com posições e eventos, mas nada é pintado: sem texto, sem imagem, preenchimento e traço transparentes. É o piso de uma vista com bitmap por baixo e uma camada transparente de interação por cima |
| `hideSubsystems`, `hideBoards`, `hideImages`, `hideText`… | escondem um tipo de conteúdo para medir quanto ele custa |
| `willChange` | `.canvas-content` vira uma camada própria do compositor |
| `noTelemetry` | descarta a telemetria durante o gesto, como faria "congelar redesenho durante o zoom" |
| `noWireColors`, `noBoardOverlay`, `noReadouts`, `noVisualState` | descartam uma fonte de redesenho de cada vez |
| `geomText` | `text-rendering: geometricPrecision` nos textos SVG |

**Fotos em PNG com a simulação rodando:** a telemetria refaz os símbolos e traria o SVG de volta. Por isso esse
caso foi medido com uma **cópia da extensão instalada** em que os SVG vetorizados foram trocados por um SVG que
só embrulha um PNG de 1 024 px (§8).

### 2.7 Máquina

Ryzen 9 5950X (16 núcleos / 32 threads). Durante as medições, as bancadas estavam desconectadas ou ociosas.

## 3. Como o esquemático desenha hoje

- **Estrutura:**
  - um `<div>` com um `<svg>` por componente;
  - os fios numa camada `<svg>` única;
  - rótulos em `<div>`;
  - tudo dentro de `.canvas-content`, que recebe `translate()` + `scale()`
    ([main.ts:5026](../extension/src/ui/webview/main.ts#L5026)).
- **Persistência do zoom:** o viewport é gravado 200 ms depois de a roda parar. Isso já estava certo.
- **Imagens dos símbolos:** o Host lê o arquivo e o embute no catálogo como `data:` URL, com o tipo do
  arquivo. Um `.svg` vai como SVG, não como imagem pronta:
  - [packageSanitizers.ts:759](../extension/src/catalog/packageSanitizers.ts#L759) para pacotes;
  - [UnifiedCatalog.ts:155](../extension/src/catalog/UnifiedCatalog.ts#L155) para o CLP.
- **Telemetria no Host** ([coreLifecycle.ts:1190–1222](../extension/src/core/coreLifecycle.ts#L1190)):
  - lê um quadro do Core a 20 Hz (`lasecsimul.simulation.telemetryRateHz`);
  - manda quatro mensagens separadas por quadro (`componentReadout`, `componentVisualState`,
    `boardOverlayReadouts`, `wireVoltages`), mais `instrumentHistory` para o osciloscópio.
- **Telemetria na Webview:**
  - cada mensagem chama `updateComponentElement` ([main.ts:11348](../extension/src/ui/webview/main.ts#L11348));
  - essa função monta o SVG do símbolo como texto (`packageSymbolSvg`), joga no `innerHTML` e recria pinos,
    títulos e listeners, **com a foto junto**.

## 4. Resultados

### 4.1 II2P13: zoom com a simulação parada, sem GPU (sessão RDP)

O que há de pesado no canvas, inspecionado no DOM:

| Conteúdo | Onde | Tamanho |
|---|---|---|
| foto vetorizada do LD301 (`ld301.svg`) | 3 instâncias de `subcircuits.hart.smar_ld301` | 6 173 curvas, 4,5 MB em base64 cada |
| foto vetorizada do FY301 (`fy301.svg`) | `subcircuits.hart.smar_fy301` | 3 170 curvas, 2,0 MB |
| foto vetorizada do CLP (`PLC_LIMPO_FINAL_2026.svg`) | `plc.instance` | 10 366 curvas, 7,5 MB |
| caldeira: polígono com `<pattern>` de tijolos, 49 textos | `subsystem.local.caldeira_b101` | 1 380 × 804 px na tela |
| 208 textos SVG, 548 linhas, 221 círculos, 38 `clipPath` | todos os símbolos | 2 149 elementos |

| Variante | CPU (núcleos) | Ack da roda p95 | Layout na thread principal |
|---|---|---|---|
| atual | **1,91** | 43–63 ms | 21–25% |
| fotos em bitmap (`bitmapImages`) | 1,01 | 33 ms | 13% |
| tijolos em cor sólida (`noPattern`) | 1,37 | 34 ms | 13% |
| **fotos em bitmap + tijolos em cor sólida** | **0,32** | 36 ms | 12% |
| sem o bloco da caldeira | 0,99 | 58 ms | 9% |
| sem caldeira, LD301 e FY301 (`hideBoards`) | 0,22–0,31 | 35 ms | 7% |
| fotos em bitmap, ladrilho dos tijolos em PNG (`patternTile`) | 1,02 (contra 1,22 só com as fotos) | 36 ms | 10% |
| `willChange` + fotos em bitmap | 1,35 | 33 ms | 13% |
| só a camada transparente de interação (`hitLayerOnly`) | **0,16** | 33 ms | 0% |

- **Fotos e tijolos explicam quase tudo.** Sem os dois, o projeto custa o mesmo que sem os blocos grandes.
- **Bitmap só no ladrilho não basta.** O custo está no próprio preenchimento por `<pattern>`, refeito a cada
  escala. Para desenho do usuário como esse, a saída geral é a camada estática em bitmap da etapa 2.
- **Camada única com `will-change` piora.** Comparada às fotos em bitmap sem a camada, a pintura na thread
  principal sobe de 127 para 1 134 ms durante o gesto: com uma camada só, cada passo repinta a camada inteira.

### 4.2 II2P13: antes e depois das fotos em PNG, nos três cenários

**WARP (bancadas hoje):**

| Situação | Atual | Fotos em PNG |
|---|---|---|
| zoom parado | **6,7 núcleos**, 27 quadros/s, roda→tela p95 109 ms | **2,5**, 32 quadros/s, 64 ms |
| rodando, sem gesto | **11,0 núcleos** (17,7 quadros/s) | **2,8** |
| zoom rodando | 8,1 núcleos, 23 quadros/s, 130 ms | 4,1, 30 quadros/s, 87 ms |

**Sem GPU (composição por software):**

| Situação | Atual | Fotos em PNG |
|---|---|---|
| zoom parado | 1,9 núcleo | 1,0–1,2 (0,33 com os tijolos em cor sólida) |
| rodando, sem gesto | 2,1 | 0,9 |
| zoom rodando | 3,0, ack p95 53–55 ms | 2,3, ack p95 40–59 ms |
| zoom rodando com `noTelemetry` | 2,6, ack p95 47 ms | 1,9, ack p95 33 ms |

Com a simulação rodando, as fotos em PNG cortam a CPU, mas não o atraso. O que ainda atrasa a roda é a
telemetria competindo com o gesto: com `noTelemetry`, o ack p95 cai de 40–59 para 33 ms.

**2 núcleos (aproximação de notebook antigo), zoom parado:**

| Variante | Duração do gesto (≈5,7 s sem atraso) | Ack da roda p95 | Esperando raster | CPU |
|---|---|---|---|---|
| atual | **8,3 s** | 88 ms | 16% | 1,18 |
| fotos em PNG | 6,0–6,4 s | 60–66 ms | 1% | 0,86–0,94 |
| fotos em bitmap + tijolos em cor sólida | **5,9 s** | 52 ms | 1% | 0,62 |

### 4.3 Placa de orifício (LD301), sem GPU, console

| Fase | Variante | Quadros/s | Roda→tela p95 | Thread principal em script+parse | CPU (núcleos) |
|---|---|---|---|---|---|
| parada | atual | 55 | 43 ms | 1% | 1,8 |
| parada | `willChange` | 59 | 41 ms | 1% | 1,8 |
| rodando | sem gesto | — | — | **54%** | 2,2 |
| rodando | atual | **39** | **130 ms** | 51% | 2,2 |
| rodando | `willChange` | 35 | 127 ms | 51% | 2,6 |
| rodando | `noTelemetry` | **56** | **44 ms** | 1% | 1,9 |

Uma rodada anterior da mesma cena deu 45 quadros/s e 88 ms com a simulação rodando. O ruído entre rodadas é
dessa ordem, mas a diferença para `noTelemetry` aparece em todas.

### 4.4 Placa de orifício, WARP

| Fase | Variante | Quadros/s | Roda→tela p95 | CPU total | dos quais no processo de GPU |
|---|---|---|---|---|---|
| parada | atual | 43 | 72 ms | 4,3 | 3,7 |
| parada | `willChange` | 33 | 93 ms | 7,3 | 6,6 |
| rodando | sem gesto | — | — | **7,7** | 6,4 |
| rodando | atual | 41 | 75 ms | 6,4 | 5,0 |
| rodando | `noTelemetry` | 44 | 70 ms | 5,5 | 4,7 |

A placa de orifício também tem um LD301, cujo símbolo é a foto vetorizada. É provável que parte dos
7,7 núcleos sem gesto tenha a mesma causa que os 11 do II2P13 (§4.2), mas isso não foi medido nesta cena.

### 4.5 ESP32 + SSD1306, sem GPU, console

Ficou em 63 quadros/s e roda→tela p95 de 32 ms em todas as variantes, parado e rodando. A cena é pequena
(7 componentes, nenhuma foto vetorizada) e o display só troca a `href` de uma imagem.

### 4.6 Placa de orifício, GTX 1650, console

| Fase | Variante | Quadros/s | Roda→tela p95 | Thread principal em script+parse | CPU total |
|---|---|---|---|---|---|
| parada | atual | 45 | 62 ms | 1% | 1,5 |
| rodando | sem gesto | — | — | **58%** | 2,4 |
| rodando | atual | 43 | 73 ms | 56% | 2,4 |
| rodando | `willChange` | 33 | 92 ms | 57% | 2,6 |
| rodando | `noTelemetry` | 46 | 64 ms | 1% | 1,5 |

Com a GPU, a rasterização sai da CPU, mas o atraso não cai.

### 4.7 Circuito sintético grande (242 componentes, 201 fios, 4 720 elementos), console

| Modo | Fase | Variante | Quadros/s | Roda→tela p95 | Script+parse | CPU total |
|---|---|---|---|---|---|---|
| sem GPU | parada | atual | 63 | 32 ms | 2% | 1,6 |
| sem GPU | parada | `willChange` | **34** | 70 ms | 1% | 1,5 |
| sem GPU | rodando | sem gesto | — | — | 42% | 1,7 |
| sem GPU | rodando | atual | 61 | 52 ms | 42% | 2,2 |
| sem GPU | rodando | `willChange` | **15** | 153 ms | 43% | 1,9 |
| sem GPU | rodando | `noTelemetry` | 63 | 33 ms | 2% | 1,7 |
| WARP | rodando | sem gesto | — | — | 36% | **3,5** |
| WARP | rodando | atual | 62 | 50 ms | 41% | 5,2 |
| GTX 1650 | rodando | sem gesto | — | — | 42% | 1,4 |
| GTX 1650 | rodando | atual | 61 | 51 ms | 43% | 1,8 |

- **Muitos componentes simples não pesam no zoom parado.** São 4 720 elementos sem foto nem `<pattern>`.
- **Promover o conteúdo inteiro a uma camada (`willChange`) quebra a cena**: 15 quadros/s rodando.

### 4.8 Custo de cada fonte de redesenho (placa de orifício, sem GPU, rodando, console)

| Variante (descarta só…) | Quadros/s | Roda→tela p95 | Script+parse |
|---|---|---|---|
| nada (atual) | 42 | 94 ms | 50% |
| cor dos fios (`wireVoltages`) | 42 | 100 ms | 50% |
| **placa do LD301** (`boardOverlayReadouts`) | **55** | **45 ms** | **10%** |
| leituras (`componentReadout`) | 47 | 85 ms | 43% |
| display e osciloscópio (`componentVisualState`, `instrumentHistory`) | 48 | 84 ms | 44% |
| texto `geometricPrecision` (CSS) | 45 | 101 ms | 48% |

- **Cor dos fios:** não pesou nestas cenas. São circuitos de corrente contínua, então a classe do fio quase
  nunca muda. Em circuitos digitais ou com relógio, as cores trocam a cada pacote e o custo cresce com o número
  de fios. Isso não foi medido.
- **`geometricPrecision`:** corta pela metade o relayout de texto durante o gesto. Não resolve a fila da
  simulação rodando.

## 5. Causas, em ordem de peso

1. **Fotos vetorizadas embutidas como SVG.**
   - O Chromium rasteriza imagem SVG de novo a cada escala, curva por curva. Com a simulação rodando, ainda a
     recria a cada pacote, porque o símbolo é refeito por `innerHTML`.
   - Não é só o LD301. O catálogo tem uma família dessas imagens:

     | Arquivo | Curvas | Tamanho | Usado em |
     |---|---|---|---|
     | `PLC_LIMPO_FINAL_2026.svg` | 10 366 | 5,5 MB | CLP |
     | `tt301.svg` | 8 034 | 4,7 MB | TT301 |
     | `ld301.svg` | 6 173 | 3,4 MB | LD301 |
     | `fy301.svg` | 3 170 | 1,5 MB | FY301 |
     | `valveGlobe.svg` | 3 142 | 1,6 MB | válvula globo |
     | tanque com agitador | 2 053 | 0,7 MB | tanque P&ID e IHM |
     | filtro de bolsa | 1 063 | 0,6 MB | P&ID |
     | bomba, soprador, motor | 914, 654, 637 | 0,3–0,5 MB | P&ID e IHM |

   - Os projetos de instrumentação usam exatamente esses equipamentos.
2. **WARP nas sessões RDP.**
   - A mesma cena custa de 2 a 3,5 vezes mais CPU que por software.
   - Com as fotos vetorizadas, o fator chega a ~5.
3. **Preenchimentos por `<pattern>` e outros desenhos pesados nos símbolos feitos pelo usuário** (subsistemas).
   São refeitos a cada escala. O ladrilho em bitmap não muda isso.
4. **Reconstrução por `innerHTML` a 20 Hz sem verificar se algo mudou.**
   - `patchBoardOverlayRuntimeVisuals` ([main.ts:2400](../extension/src/ui/webview/main.ts#L2400)) refaz
     **todos** os itens da placa a cada pacote. Sozinho, leva a thread principal de 10% para 50% na placa de
     orifício.
   - `componentReadout` ([main.ts:13648](../extension/src/ui/webview/main.ts#L13648)) repinta todo componente
     que **tem** leitura, não só os que mudaram. É a fonte dominante no circuito grande.
   - `instrumentHistory` ([main.ts:13711](../extension/src/ui/webview/main.ts#L13711)) reconstrói o
     osciloscópio inteiro.
   - `refreshReadouts` ([main.ts:14046](../extension/src/ui/webview/main.ts#L14046)) faz um `querySelector` por
     componente.
   - `wireVoltages` ([main.ts:13774](../extension/src/ui/webview/main.ts#L13774)) busca cada fio com `find`
     dentro do laço, um custo quadrático.
5. **O zoom não conta como gesto.** `isInteractiveGestureInProgress`
   ([main.ts:853](../extension/src/ui/webview/main.ts#L853)) cobre o arrasto de componente e de fio, mas não a
   roda nem o pan. A telemetria disputa a thread com cada passo de zoom.
6. **Relayout dos textos SVG a cada passo de zoom.**
   - O SVG ajusta o tamanho da fonte à escala da tela, e o Chromium refaz todo `<text>` quando o `transform` do
     ancestral muda.
   - No II2P13, é 21–25% da thread principal durante o gesto, mesmo parado.
7. **Rasterização inteira a cada escala.**
   - É o custo de fundo de qualquer conteúdo vetorial.
   - Em cenas sem fotos e sem `<pattern>` é tolerável: o circuito de 4 720 elementos fica em 60 quadros/s.
8. **Teto de ~32 quadros/s no RDP.** Não é causa de lentidão, mas limita o melhor resultado possível nas
   bancadas.
   - O RDP entrega no máximo cerca de 30 quadros/s por padrão
     ([Microsoft: "Frame rate is limited to 30 FPS in Windows-based remote sessions"](https://learn.microsoft.com/en-us/troubleshoot/windows-server/remote/frame-rate-limited-to-30-fps)).
   - O valor de registro `DWMFRAMEINTERVAL`, descrito no mesmo artigo, sobe o limite para 60, ao custo de mais
     CPU e rede por sessão. Não é recomendado agora.

## 6. Opções

### Etapa 1. Correções pontuais, sem trocar a arquitetura (dias)

| # | O que | Ganho (medido ou estimado) |
|---|---|---|
| 1.1 | **Fotos vetorizadas viram bitmap.** No empacotamento, ou no Host ao montar o catálogo, todo `.svg` de imagem com milhares de curvas vira PNG de 1 024 px no maior lado com `@resvg/resvg-js`, que a extensão já empacota. O catálogo passa a apontar para o PNG; o ícone da paleta pode continuar em SVG | medido no II2P13: WARP rodando sem gesto 11,0→2,8 núcleos; zoom parado 6,7→2,5 (WARP) e 1,9→1,0–1,2 (software). De quebra, cada foto fica de 2,4 a 6 vezes menor no catálogo enviado à Webview (`ld301.svg` 3,3 MB → 0,7 MB) |
| 1.2 | **Rede de segurança na Webview:** `<image>` com SVG grande que vem do projeto do usuário é rasterizado uma vez num `canvas` e trocado por PNG em cache por conteúdo. É exatamente a variante `bitmapImages` | o mesmo ganho de 1.1 para imagens que não vêm do catálogo |
| 1.3 | **Bancadas sem aceleração de hardware:** `"disable-hardware-acceleration": true` no `argv.json` do VS Code de cada usuário das bancadas, aplicado uma vez pelo administrador, ou atalho com `--disable-gpu` | medido no II2P13 com fotos em PNG: zoom parado 2,5→1,1 núcleo; rodando sem gesto 2,8→0,9. Na placa de orifício, 7,7→2,2 |
| 1.4 | A extensão detecta sessão remota (`SESSIONNAME` = `RDP-Tcp#…`) com pintura WARP e oferece aplicar 1.3, mostrando o que muda e pedindo para reiniciar | evita depender de cada aluno ou de cada instalação |
| 1.5 | Redesenhar só o que mudou: comparar leitura, estado da placa e histórico com o valor anterior; atualizar atributo ou texto em vez do `innerHTML`. Começar por `patchBoardOverlayRuntimeVisuals` | medido como teto (`noBoardOverlay`): 42→55 quadros/s, roda→tela p95 94→45 ms, thread principal de 50% para 10% na placa de orifício |
| 1.6 | Zoom e pan contam como gesto: a telemetria visual fica suspensa durante a roda e por mais ~150 ms; ao fim, aplica só o último estado | medido (`noTelemetry`): no II2P13 com fotos em PNG, ack p95 40–59→33 ms rodando; na placa de orifício, 39→56 quadros/s |
| 1.7 | Um quadro de telemetria por mensagem (hoje são quatro), aplicado por `requestAnimationFrame`; `Map` de id para elemento nos rótulos e fios | menos tarefas por pacote; tira o custo quadrático dos fios |
| 1.8 | **Modo leve** (pedido): sem cor dos fios por tensão (todos os fios ficam estáticos e o Host deixa de pedir as tensões), valores a 5–10 Hz, display com menos quadros; opção nas configurações e na barra, sugerida junto com 1.4 | a taxa menor corta o custo de fundo; a cor dos fios só pesa em circuitos digitais ou com relógio, ainda não medidos |

### Etapa 2. Desenho por camadas: corpo fixo em bitmap, partes vivas em SVG (2 a 4 semanas)

É o desenho por camadas sugerido no pedido. A interação não muda: pinos, alças e seleção continuam como
estão.

- **Por componente:**
  - **camada estática**: um `<canvas>` com o corpo do símbolo (linhas, textos fixos, fotos, padrões),
    rasterizado a partir do SVG que já existe;
  - **camada viva**: um `<svg>` com **só** os nós que mudam durante a simulação.
- **O catálogo já marca as partes vivas.** Dos 315 itens, 294 são desenhados por dados declarativos
  (`package`). Em 67 deles, as partes vivas estão marcadas nas primitivas: 77 com `stateFill`, 65 com
  `stateText`, 325 com `stateVisible`, 1 com `stateHref`. Não há separação a fazer à mão. Os desenhados em
  código (osciloscópio, analisador lógico, `graphics.*`) precisam do mesmo corte, feito à mão.
- **Bitmap por nível de zoom:**
  - cada camada estática é guardada em degraus de escala (×√2);
  - durante a roda, **nada é redesenhado**: o Chromium só escala bitmaps prontos;
  - ~200 ms depois de a roda parar, os componentes **visíveis** são redesenhados no degrau novo, em fatias,
    sem bloquear a thread;
  - há um limite de memória: lado máximo do bitmap e total de pixels.
- **O que isso resolve:**
  - fotos, `<pattern>` e qualquer desenho pesado feito pelo usuário custam **uma vez por degrau**, não a cada
    passo;
  - os textos fixos entram no bitmap, então acaba o relayout de texto SVG (21–25% da thread no II2P13);
  - a telemetria só toca a camada viva.
- **Teto medido:** com a caldeira, o LD301 e o FY301 escondidos (`hideBoards`), ou com fotos e tijolos em
  bitmap, o zoom parado do II2P13 custa **0,22–0,32 núcleo**, contra 1,91 hoje.
- **Camada transparente de interação** (proposta do pedido): o desenho visível fica em bitmap, e por cima
  ficam os mesmos elementos de hoje, invisíveis, só para mouse, teclado e acessibilidade.
  - Medido (`hitLayerOnly`): esses 2 149 elementos sem nada pintado custam **0,16 núcleo** no zoom, sem
    nenhum layout.
  - Toda a interação de hoje (acerto de pino e fio, seleção, arrastos, menus) continua funcionando, então
    não é preciso reescrevê-la como na etapa 3.
  - Transparente não é escondido: `display: none` e `visibility: hidden` deixam de receber o mouse. Os
    elementos ficam com preenchimento e traço transparentes.
  - O bitmap deve ser **por componente**, não um só para a cena inteira:
    - a cena inteira em zoom 4 passaria de centenas de MB e do lado máximo de 16 384 px do navegador;
    - mover, apagar ou selecionar um componente exigiria repintar um pedaço do bitmap grande;
    - com um bitmap por componente, o navegador compõe tudo, e o bitmap anda junto com o componente.
- **Fios:** continuam numa camada SVG única, que não pesou em nenhuma cena. Com o modo leve, não mudam durante
  a simulação.
- **Cuidados:**
  - **nada de camada única com `will-change`**: medido, piora em todas as cenas (§4.1, §4.7);
  - SVG desenhado em `canvas` não vê as fontes da Webview, então os textos precisam usar fonte do sistema ou
    fonte embutida, com aprovação visual;
  - imagem borrada por até ~200 ms durante o zoom, como num mapa.

### Etapa 3. Vista nova em canvas (2 a 3 meses)

É a troca completa da parte de vista: fundo, cena estática em blocos por nível de zoom, camada viva e camada
de interação; o DOM fica só com campos de texto, iframes do Laboratório e diálogos.

- **Ganho:** torna o custo do zoom independente do tamanho da cena.
- **Custo:** reescreve quase toda a interação. O `main.ts` tem 448 criações de elemento, 284
  `addEventListener` e 26 capturas de ponteiro.
- **Risco:** o histórico dos fios ([doc 48](48-reengenharia-conexoes-simulide.md)) mostra o quanto essa parte
  é sensível.
- **Quando:** pelas medições, a etapa 2 já leva o II2P13 ao teto (§4.1). A etapa 3 só se justifica se o
  objetivo passar a ser cenas de centenas de componentes pesados com zoom fluido no WARP.

## 7. Recomendação

1. **Primeiro, o que é configuração ou troca de arquivo:**
   - 1.1 (fotos em bitmap) e 1.3 (bancadas sem aceleração de hardware). São as duas maiores reduções medidas
     e quase não têm risco.
   - Depois, testar 1.3 com uma bancada, comparando o Gerenciador de Tarefas com e sem a opção.
2. **Em seguida, o que afeta a simulação rodando:** 1.5, 1.6 e 1.7, com o modo leve (1.8) e o aviso de sessão
   remota (1.4).
3. **Medir de novo o II2P13** nas três situações: bancada (RDP), RDP sem aceleração e 2 núcleos. Pelos números
   de §4.1, o que sobra no zoom parado depois da etapa 1 é a caldeira (`<pattern>`) e o relayout de texto. A
   **etapa 2** resolve os dois.
4. **Etapa 3** só como projeto próprio, se as medições depois da etapa 2 mostrarem necessidade.

## 8. Como reproduzir

```
cd extension
npm run compile
node test/e2e/measure-zoom-performance.cjs <rótulo> --fixture=<cópia do .lsproj> --gpu=off|warp|hardware [--cpus=2]
node test/e2e/summarize-zoom-performance.cjs <rótulo> [<rótulo>...]
```

Opções da bancada:
- `--variants=` escolhe as variantes;
- `--no-run` mede só a simulação parada;
- `--keep-trace` guarda o trace para abrir no DevTools;
- `--cpus=N` prende o VS Code de teste em N núcleos físicos;
- `--gesture=bursts` dá o zoom em 10 rajadas de 10 passos com pausas de 450 ms, em vez de um gesto contínuo;
- a variante `noLayers` desliga a etapa 2; antes de cada medição, a bancada espera os bitmaps ficarem prontos;
- `ZOOMLAB_EXTRA_CATEGORIES` acrescenta categorias ao trace;
- `LASECSIMUL_WIRE_LAB_EXTENSION` usa outra cópia da extensão, como a instalada.

**Fotos em PNG com a simulação rodando** (§4.2):
1. copiar a extensão instalada;
2. na cópia, trocar cada SVG com `VTracer` de `bundled/subcircuits` e `bundled/Icones` por um SVG que embrulha
   o PNG renderizado pelo `@resvg/resvg-js` da própria extensão;
3. apontar `LASECSIMUL_WIRE_LAB_EXTENSION` para a cópia.

**Cuidados ao medir:**
- A janela de teste aparece na sessão de quem roda. A entrada é por CDP, então o mouse do usuário fica livre.
- O lançador desliga o modo econômico do Chromium para janelas cobertas. Sem isso, uma janela atrás de outra
  cai para 1 quadro/s e invalida a medição.
- Numa sessão RDP, `--gpu=hardware` cai para software (o Chromium lista o "Microsoft Basic Render Driver").
  Medições com a GTX 1650 só valem no console.

## 9. O que foi implementado (etapas 1 e 2, 2026-12-11)

### 9.1 Resultado no II2P13

Mesma bancada e mesma cópia do projeto das seções 4.1 e 4.2. "Só etapa 1" é a variante `noLayers`: o código
novo com as camadas desligadas.

| Situação | Antes (§4) | Só etapa 1 | **Etapas 1 + 2** |
|---|---|---|---|
| zoom parado, sem GPU | 1,91 núcleo, layout 21–25% da thread | 1,21, layout 1 422 ms | **0,22**, layout 56 ms |
| zoom rodando, sem GPU | 3,0 | 1,91 | **0,84–0,90** (0,42 é o Core) |
| rodando sem gesto, sem GPU | 2,1 | — | **0,65** (0,39 é o Core) |
| zoom parado, WARP | 6,7 | 2,49 | **1,83** (1,66 no processo da GPU) |
| zoom rodando, WARP | 8,1 | 3,33 | **2,31–2,62** |
| rodando sem gesto, WARP | 11,0 | — | **0,84** |
| zoom parado, 2 núcleos | 8,3 s de gesto, 1,18 núcleo | 6,9 s, 0,90, 4 tarefas longas | **5,8 s** (≈ sem atraso), **0,33**, nenhuma tarefa longa |
| zoom em rajadas (`--gesture=bursts`), parado, sem GPU | 10 tarefas longas, soma 1 088 ms, máx. 158 ms | 0 | **0**, 0,13 núcleo |

- **O teto previsto em §6 foi alcançado.** O zoom parado custa 0,22 núcleo, o mesmo dos testes `hideBoards`
  (0,22–0,31) e `hitLayerOnly` (0,16). O layout de texto, que era o maior custo na thread principal, caiu de
  1 422 para 56 ms.
- **No WARP, o que sobra é a composição.** O processo da GPU gasta 1,5–1,9 núcleo para compor os bitmaps
  prontos, a 32 quadros/s. A pintura por software custa 0,22 no mesmo gesto. Para as bancadas, o aviso 1.4
  (desligar a aceleração de hardware) continua sendo a maior economia.
- **A tela acompanha a mão em 2 núcleos.** O gesto de 180 passos leva 5,8 s, contra ≈5,7 s sem atraso.

### 9.2 Etapa 1

| # | Como ficou | Onde |
|---|---|---|
| 1.1 | Feito. Um SVG pesado vira PNG antes de chegar à Webview. "Pesado" é uma destas duas coisas: assinatura do VTracer com 64 KB ou mais; ou 192 KB ou mais com 400 ou mais `<path>`. O PNG fica com 1 024 a 2 048 px no maior lado, renderizado pelo `resvg`. Três caches: o PNG pré-gerado ao lado do SVG pelo `package-release.js` (`<arquivo>.svg.<chave>.raster.png`), o disco (`globalStorage/raster-cache`) e a memória. Qualquer falha devolve o SVG original. Os dados chegam à Webview em `data:`, mas a partir de 16 KB a Webview os troca por URLs `blob:`, para não carregar megabytes de texto no DOM | `catalog/rasterizedImages.ts`, `packageSanitizers.ts`, `webview/imageUrls.ts` |
| 1.2 | Coberto pela etapa 2. Uma imagem do usuário entra no bitmap do corpo do símbolo | — |
| 1.3 + 1.4 | Feito. A detecção usa o renderizador e não a sessão: 4 s depois de abrir, a Webview informa o renderizador WebGL. No Windows, se for o "Microsoft Basic Render Driver" (WARP), a extensão oferece **uma vez** desligar a aceleração ("Desligar aceleração" / "Agora não"). Ao aceitar, grava `"disable-hardware-acceleration": true` no `argv.json` e pede para fechar e reabrir todas as janelas do VS Code. Cobre bancadas RDP e notebooks sem driver de vídeo. Depois, o item "Aceleração de hardware" no menu "..." da paleta de componentes liga e desliga a mesma opção, com o botão "Fechar o VS Code agora". A opção é do Chromium e só é lida quando o VS Code abre: recarregar o esquemático ou a janela não a muda | `ui/renderEnvironment.ts` (puro, testado), `ui/renderEnvironmentAdvice.ts` |
| 1.5 | Feito. Cada componente guarda a chave do último desenho e só é refeito se ela mudar. Os overlays de placa só são repintados quando o markup muda. Leituras e cores de fio só são escritas quando mudam | `main.ts` (`componentRenderMemo`, `boardOverlayPatchedMarkup`) |
| 1.6 | Feito. A roda e o pan seguram a repintura da telemetria até 160 ms depois do último passo; depois, só o estado mais recente é aplicado | `main.ts` (`isViewportGestureInProgress`) |
| 1.7 | Feito na Webview. As quatro mensagens por quadro são acumuladas e pintadas uma vez por `requestAnimationFrame`. Leituras e fios são achados por `Map`. O Host ainda envia quatro mensagens | `main.ts` (`scheduleTelemetryRepaint`) |
| 1.8 | Parcial. A configuração `lasecsimul.simulation.wireVoltageColors` e o comando "LasecSimul: Ligar/desligar cores de tensão nos fios" desligam a cor dos fios: o Host deixa de pedir as tensões e limpa as cores uma vez. Há um botão na barra da paleta de componentes, com um ícone para cada estado; vale na hora, sem reiniciar. A taxa menor de telemetria não foi feita | `core/coreLifecycle.ts`, `package.json` |
| extra | O enquadramento (zoom/pan) é gravado por uma mensagem leve, `viewportChanged`, sem diff nem Core. Antes, cada pausa da roda mandava o projeto inteiro ao Host (`projectChanged`): uma tarefa de ~110 ms por pausa | `main.ts` (`persistViewport`), `extension.ts` |

### 9.3 Etapa 2: `webview/symbolLayers.ts`

- **Por componente**, o corpo do símbolo (`g.component__symbol-body`) é dividido em nós desenháveis:
  - **fixos**: vão para um PNG num `<img>` atrás do `<svg>`;
  - **vivos**: ficam no `<svg>`.
  - Quando um nó vivo está por baixo de um fixo, o fixo vai para um segundo `<img>`, por cima.
  - Os nós fixos ficam no `<svg>` com `display: none` (`data-layer-static`). O `<svg>` continua sendo a fonte
    da verdade e a camada de interação: pinos, seleção, áreas de clique.
- **O que é vivo é aprendido**, não lido do catálogo:
  - um nó cujo conteúdo muda entre duas atualizações vindas da telemetria passa a ser vivo para sempre;
  - edição do usuário não conta;
  - áreas de clique e elementos que o `main.ts` altera direto (`*hit-zone`, `*-hit`,
    `viewspec-interaction-*`, `foreignObject`, `[tabindex]`, …) são vivos desde o início;
  - se mais de 60% dos nós (e mais de 48) mudam, como num gráfico, o símbolo fica todo em SVG.
  - O aprendido vale também para símbolos desenhados em código, que não têm `stateFill` nem `stateText`.
- **Entra em camadas o símbolo que vale a pena:** 12 nós ou mais, ou imagem, `<pattern>` ou qualquer texto.
  Um texto já basta: cada texto SVG refaz layout a cada passo de zoom.
- **Degraus de escala de 2^(1/8)** (~9%), arredondados para o mais próximo:
  - o bitmap fica no máximo ~4% fora da escala da tela;
  - degraus de √2, como dizia §6, deixavam fios e textos visivelmente macios.
- **Redesenho:**
  - um símbolo por vez, nunca durante um gesto, os visíveis primeiro;
  - durante a roda, o navegador só escala o PNG pronto;
  - o PNG é guardado pelo **conteúdo fixo + degrau**: componentes iguais e elementos recriados pelo `render()`
    reaproveitam o mesmo bitmap. No II2P13, 15 dos 96 símbolos em camadas vêm desse reaproveitamento.
- **Limites:**
  - 4 096 px de lado e 8 Mpx por bitmap. Acima disso, o símbolo volta ao SVG, que no zoom alto é mais nítido e
    é o único à vista;
  - 96 MB de PNG guardados;
  - 96 PNGs sem uso.
- **Tema:** trocar de tema refaz todos os bitmaps (cores e fontes vêm do CSS e são copiadas para o bitmap).
- **Diagnóstico:** `window.__lasecSymbolLayers.stats()` e `.setEnabled(false)` no console da Webview. A
  variante `noLayers` da bancada usa o segundo.

**Decisões diferentes da proposta de §6:**
- **`<img>` com PNG, não `<canvas>`.** O Chromium compõe cada `<canvas>` numa camada própria. Com ~100 deles,
  a página inteira perdia a suavização de subpixel do texto e ficava levemente borrada. Um `<img>` é pintado
  junto do resto, como as fotos.
- **Nós fixos escondidos, não transparentes.** Um texto transparente continua refazendo layout a cada passo,
  que era justamente o custo. O que recebe mouse é marcado como vivo.

**O que se perde:**
- O texto dentro do bitmap tem suavização em tons de cinza, sem a de subpixel (LCD). A diferença só aparece
  ampliando a tela.
- Logo depois de um zoom, até o redesenho do degrau novo, o bitmap fica escalado do degrau anterior. Isso é
  ~35 ms por símbolo, um por vez: no II2P13, 1 a 2 s até o último símbolo à vista ficar no degrau novo.
- Na primeira simulação, cada símbolo é redesenhado algumas vezes enquanto as partes vivas são aprendidas: 87
  redesenhos no II2P13, ~32 ms cada, nunca durante um gesto.
- Um desenho do corpo que sai da caixa do componente deixa de receber clique fora dela. Dentro da caixa, o
  clique vai para o próprio `.component`, como antes.

### 9.4 O que ficou de fora

- 1.8, parte que falta: telemetria a 5–10 Hz.
- 1.7 no Host: juntar as quatro mensagens de telemetria em uma.
- Etapa 3: pelos números de §9.1, não é necessária no II2P13.
- Bancada real: as medições acima são do servidor, numa sessão RDP com a bancada de teste. Falta confirmar
  com os alunos e com os thin clients, com o Gerenciador de Tarefas.
