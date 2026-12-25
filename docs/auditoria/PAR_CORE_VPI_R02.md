# Par Core/VPI no fluxo de build — R02/R09 parcial

Em 25/12/2026, o build agregado e o de desenvolvimento passaram a compilar
também o VPI. O empacotador verifica o par Core/VPI antes de copiar os
artefatos e novamente no staging. Uma montagem privada com o **executável
principal real do Core**, VPI do script normal e layout com espaços passou
em sete cenários pelo cliente IPC da extensão. Isso integra o ganho das
[notificações FPGA](NOTIFICACOES_FPGA_R09.md) ao fluxo de montagem; não é
aceite do instalador ou da auditoria completa.

## Recibos e montagem

`fpga-runtime-pair.js` registra o hash de cada binário e a impressão de
nove fontes da implementação de notificações, incluindo a ABI e o VPI.
Os builders capturam essas fontes antes e conferem depois da compilação.
O recibo fica ao lado do artefato, em `<binário>.fpga-pair.json`.

O `build-core.js` registra o recibo ao construir o executável principal;
alvos somente de testes não carimbam um executável antigo. Seu paralelismo
padrão passou a dois jobs. O builder VPI mantém o destino anterior por
padrão e aceita `--out-dir <pasta>` para montagens isoladas. F5 agora inclui
esse passo; GHDL e GCC compatível continuam sendo pré-requisitos de build,
com os overrides de toolchain já existentes.

O empacotador recusa recibo ausente, binário modificado e fontes FPGA
anteriores. Copia também o recibo do Core e mantém o do VPI, conferindo
os bytes após o staging. Os dez controles próprios cobrem par válido,
recibos ausentes, alteração dos dois binários, fonte antiga, apenas um
lado recompilado, edição durante o build, componente/versão incorretos
e mudança para um diretório com espaços.

O recibo verifica **consistência desses fontes e bytes**, sem assinatura
de procedência. Não certifica sozinho todo fonte do Core, opções do
compilador, SDK, dependências, licenças ou reconstrução limpa. O build
normal ainda depende do CMake; os gates de R02 continuam necessários.

## Executável principal real e IPC

O montador privado leu `compile_commands.json` do Core verificado e
comparou as opções de cada unidade do alvo principal com as dos objetos
comuns. Reutilizou **80 objetos com opções iguais** e recompilou as cinco
unidades adicionais do alvo: `main.cpp` e quatro unidades do compilador
CLP. Ligou as **85 unidades do executável principal**, com a biblioteca
checked e as bibliotecas do alvo. Não usou um main substituto ou o wrapper
de captura dos ensaios anteriores. É montagem incremental, não build limpo.

O VPI foi construído por `scripts/build-fpga-vpi.js --out-dir ...` no layout
`extension with spaces/bundled/fpga/ghdl-vpi/build/win-x64`. O Core ficou em
`bundled/core/build/Release`. A verificação dos recibos passou nessa
montagem; os binários aceitos anteriores não foram substituídos.

O ensaio usa o `CoreClient` real. O resolvedor FPGA da extensão seleciona
o VPI do bundle, sem o override de teste usado nas campanhas nativas.
Somente os objetos VS Code de configuração/contexto são representados
pelo harness Node; não é um teste da GUI. Uma
[verificação adicional](execucao/r02-fpga-runtime-pair/core-resolution.json)
confirma que o resolvedor de executável do Core seleciona o mesmo binário
executado nos sete cenários.

Os cenários 1x/1,5x/2x/2,5x/3x/Livre/troca analisam e executam RTL real
de encaminhamento de um clock de 50 Hz para o AudioOut a 48 kHz. O Core
principal recebe configuração, topologia e comandos pelos verbos de
produção. Cada cenário conserva um prefixo comum de **4.096 amostras**
com timestamps racionais e bytes iguais entre fatores, contendo níveis
altos e baixos. Não se comparam durações finais diferentes produzidas por
uma parada solicitada pelo host como se fossem a mesma janela.

Dois leitores independentes recebem todo o histórico de cada execução,
com bytes iguais. O ACK do leitor rápido não libera a retenção do lento;
o ACK durante pausa não produz novas amostras. Stop fecha a cauda e todos
os lotes retornam sem perda. A grade temporal é conferida amostra a amostra.
Esses ensaios não incluem MCU/CLP nesse circuito IPC, reprodução sonora,
gráfico Webview ou capacidade sustentada de 3x. A matriz mista nativa de
14 cenários permanece como evidência complementar.

## Evidências e continuidade

[Manifesto](execucao/r02-fpga-runtime-pair/manifesto.json) e
[pacote textual](execucao/r02-fpga-runtime-pair/evidencia-texto.zip): 57
entradas com recibos, comandos, hashes, fontes próprios e logs de execução.
A conferência adicional do resolvedor é o sidecar vinculado acima.
Logs de compilação, binários, headers de terceiros e telemetria privada
do computador permanecem fora da publicação. O monitor do PC continuou ativo.
Dois scripts foram normalizados de CRLF para LF na conferência final;
o manifesto vincula os hashes anteriores/atuais e exige diferença somente
de finais de linha. As cópias efetivamente executadas foram preservadas.

Runners: `assemble_fpga_runtime_pair.py`,
`extension/test/e2e/run-fpga-paired-runtime.cjs` e
`publish_fpga_runtime_pair.py`. Os scripts de build/empacotamento normais
foram atualizados; não foi executado o empacotador completo de instaladores
nem sobrescrito o runtime instalado. GHDL externo continua sendo usado
nesta montagem parcial. Distribuição/CI/notices, GUI/monitor, desempenho
sustentado, IRQ100k, soak/RSS, hardware e lifecycle global continuam abertos.
A meta integral permanece ativa.
