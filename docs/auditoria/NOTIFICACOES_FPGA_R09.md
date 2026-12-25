# Notificações Core/GHDL e matriz mista — R09/R10 parcial

Continuação: o [par Core/VPI no fluxo de build](PAR_CORE_VPI_R02.md)
acrescenta recibos e conferência de staging, com montagem privada do main
real e sete cenários IPC. O instalador completo e o runtime instalado
continuam fora desse aceite.

Em 25/12/2026, o transporte FPGA ganhou notificações de comando/resposta no
Windows. No circuito misto com áudio, o primeiro processo serviço/Livre
passou de **156,95 s para 2,11 s observados**, conservando todos os hashes
dos históricos. Depois passaram os **14 cenários** exclusivo/serviço nos
fatores 1,00x, 1,50x, 2,00x, 2,50x, 3,00x, Livre e troca em execução.
Isso fecha esta matriz funcional nativa; não certifica 3x sustentado,
reprodução sonora, Webview ou a auditoria integral.

## Alteração e invariantes

O Core cria dois eventos auto-reset associados ao nome único de cada arena.
Publica `commandSeq` com release antes de sinalizar o comando. O VPI mantém
o acquire desse contador, executa o avanço e publica dados/`replySeq` antes
de sinalizar a resposta. O Core continua conferindo `replySeq` com acquire.
Um evento é somente uma dica de despertar: não confirma comando, não
substitui o contador e não permite avançar o tempo virtual.

`RtlBackend` oferece uma espera limitada, repassada pelo controller e pelo
backend GHDL. O watchdog continua no componente FPGA. A espera do Windows
solicita no máximo 1 ms por chamada; atraso de escalonamento do host não é
uma garantia de prazo físico. Sinais antecipados ficam retidos; sinais
obsoletos voltam ao polling. Falha/ausência do par de eventos mantém polling,
inclusive com um peer anterior. As estruturas, versão e capacidades da
arena não mudaram. Não há spin contínuo nem alteração de grants, clocks,
amostragem, ordenação ou tolerância temporal. Fora do Windows, permanece a
espera anterior, sem alegação de ganho de desempenho nessa plataforma.

O Core fecha seus handles com a arena; o VPI fecha os seus no encerramento.
Os testes verificam sinais anteriores à espera, auto-reset, sinais sem
resposta válida, fechamento e falha parcial de criação por colisão com
outro tipo de objeto. Esse controle exige fallback, sem falso sucesso.

## Comparador de transporte real

Foram sete rodadas intercaladas das quatro combinações, **28 janelas**.
Cada processo compila/elabora o mesmo RTL próprio, aquece com 64 comandos
e mede 2.048 comandos, alternando entrada/saída. Todos confirmam o valor
e instante exatos de cada resposta. As medições excluem compilação,
partida e aquecimento. O cliente usa MSVC/O2, owner na CPU lógica 4 e
afinidade restaurada. O plano de energia ficou igual; frequência efetiva
e carga concorrente do host não foram isoladas.

| Ponte de arena | VPI | Mediana para 2.048 comandos |
|---|---|---:|
| Anterior | Anterior preservado | 4,486068 s |
| Notificação | Anterior preservado | 3,704943 s |
| Anterior | Notificação | 4,451791 s |
| Notificação | Notificação | 0,022299 s |

A mediana das sete razões pareadas anterior/anterior contra novo/novo foi
**201,001x no transporte isolado**. Não é fator de velocidade do circuito.
O caminho anterior da ponte é seu fonte congelado, com um adaptador de
espera de 1 ms para a interface atual. As demais classes do cliente são
comuns aos dois caminhos. O VPI anterior é o artefato preservado por hash;
não se alega reconstrução de seu toolchain original. O VPI novo foi
compilado em diretório privado com o GCC atual. Quatro controles com RTL
invertido foram rejeitados antes das janelas medidas.

## Circuito misto e regressões

O cenário serviço/Livre de preparação levou **2,108647 s**, ante
156,948954 s da referência anterior: razão observada **74,43x** entre
esses processos. Ambos incluem partida, pausas, retenções, ACKs e Stop;
não são pares de janelas sustentadas ou uma decomposição exata do custo.
Na matriz posterior, os processos ficaram entre 1,609 e 2,043 s.

Em todos os 14 cenários, os três hashes completos coincidiram com a
[referência anterior](AUDIO_MISTO_NATIVO_R09.md), incluindo a cauda fechada:

- **540.974 amostras de áudio por leitor**, a 48 kHz, com leitores iguais.
- **112.714 linhas de osciloscópio** e **112.714 de analisador lógico**.
- **56 retenções** reais, pausa preservada após ACK, Stop sem mudar os bytes.
- **112 pontos** do circuito FPGA → CLP/TON → F411/EXTI → FPGA iguais.

Os dois firmwares sem eco foram recusados pela checagem do circuito.
Passaram também oito processos GCC/MSVC de arena/backend/lockstep/circuito
real usando o VPI anterior. O teste de múltiplas instâncias FPGA também
integra a regressão sem MCU com o módulo novo. Outros doze casos verificam
seis modos em cada compilador: resposta imediata/atrasada, timeout,
processo morto, recusa e overflow. A falha permanece terminal.

As tentativas do fixture foram preservadas: construtor sem argumentos e
orçamento curto compartilhado indevidamente entre resposta atrasada e
timeout. O teste final mantém 20 ms somente para o caso de timeout e dá
500 ms aos demais modos, exigindo retorno em menos de dois segundos.
A tentativa inicial de flags GHDL também ficou registrada: o parser POSIX
removia barras dos caminhos Windows; a versão aceita preserva as barras.

## Construção e entrega

Os builds Core anteriores foram copiados antes de configurar e atualizar:
33 passos GCC e 146 MSVC, com os 80 objetos comuns de cada grafo ligados.
Ficaram byte idênticos 137/142 e 18/145 objetos copiados, respectivamente;
essas contagens incluem alvos além dos clientes e não são equivalência
semântica de objetos. É reconstrução incremental, sem rebuild limpo de
distribuição. Compilações tiveram no máximo dois jobs; campanhas foram
sequenciais. O cliente misto do Core foi reutilizado por hash, sem uma
nova compilação grande para cada campanha.

A DLL ARM continua
`6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`.
O smoke IRQ100k teve oito janelas e continuou aproximadamente em 0,28x;
não demonstra ganho de IRQ nem resolve sua regressão histórica.

O VPI instalado anterior e todos os artefatos aceitos foram preservados.
Os ensaios apontam explicitamente para o VPI privado verificado. A entrega
do aplicativo precisa reconstruir/empacotar Core e VPI juntos para obter
o caminho completo de notificações. Distribuição/CI/licenças continuam
abertos, assim como interface/monitor sonoro, soak/RSS, 3x sustentado,
sete plataformas e periféricos, fidelidade física e lifecycle global.
A meta integral permanece ativa.

[Manifesto](execucao/r09-fpga-notifications/manifesto.json) e
[pacote textual](execucao/r09-fpga-notifications/evidencia-texto.zip): 174
entradas com metadados, comandos, resultados, logs de execução e fontes
próprios antes/depois. Logs de compilador ficam privados, com hashes nos
recibos, pois podem citar corpos de headers de terceiros. Não há binários,
corpos de terceiros ou telemetria privada do PC. Runners:
`build_fpga_notifications.py`, `benchmark_core_irq_backends.py` com os
quatro alvos FPGA/GHDL, `benchmark_fpga_notifications.py`,
`test_checked_three_engine_speed.py --audio --vpi-report <report> --reuse-core-client`
e `verify_fpga_notification_regressions.py`. Os comandos completos estão
nos relatórios; os artefatos locais vinculados ainda são necessários.
