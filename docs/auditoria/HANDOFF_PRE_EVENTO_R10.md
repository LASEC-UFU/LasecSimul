# Handoff automático antes dos eventos — R10

## Entrega

O Scheduler do produto ganhou setBeforeEventCallback. O hook é opcional e roda
fora do mutex do Core, no instante monotônico do evento, antes da ação do produtor
ou observador. A recuperação anterior agora usa esse ponto: os callbacks de IRQ,
escrita estilo DMA e observação não chamam recover; recebem o estado já recuperado.

Passaram **72 processos diferenciais**, dois controles nativos de recuperação/
sincronização, um controle nativo independente que remove apenas a chamada do
hook, quatro cenários GCC com controle negativo e **sete CTests MSVC**. O Main
atual foi reconstruído e o cliente foi ligado ao seu grafo completo.

Não houve medição de throughput nesta etapa. O hook não habilita automaticamente
execução futura nos runtimes existentes. Registro dos participantes e memória
gerenciada, contrato completo de solver/acessos e lease assíncrona continuam
pendentes. A auditoria e a meta de 3x permanecem ativas.

## Contrato do hook

A instalação ocorre antes da execução, como os demais hooks do Scheduler. O
callback recebe o instante Core atual e a identidade do Timer, ou nullptr para
um evento avulso/de componente. Isso permite ao coordenador reconhecer a própria
conclusão settled e não cancelar indevidamente seu bloco nessa fronteira.

A chamada acontece depois de retirar o evento e selecionar seu instante
monotônico, fora de m_mutex, antes do callback da ação. Abrange eventos hard,
quiet, timers e eventos de componente sem callback. Quando o hook está ausente,
o caminho rápido dos eventos de componente sem callback permanece preservado.

O hook não salta eventos, não muda timestamps nem concede tempo futuro. Os
inputs ordinários e o observador quiet empatados continuam antes da CPU settled.
O teste recupera com cutoff=(ns−1)×1000, materializando só o prefixo anterior ao ns
do input, e rearma a CPU atrás da fila já existente.

Uma exceção do hook impede a ação daquele evento e propaga a falha. O evento já
foi retirado; **não é repetido automaticamente**. O dono do participante ainda
deve resolver/abortar qualquer token nativo vivo antes de liberar recursos ou
retomar a execução. O hook não implementa sozinho retry, teardown ou uma barreira
para todos os acessos do solver e ponteiros brutos.

Instalar/trocar o hook revoga as declarações OtherInput anteriores. Uma janela
de especulação passa a exigir cobertura dessa categoria quando o hook existir.
Não se transforma um callback novo desconhecido numa promessa de estabilidade.

## Recuperação automática com TCG real

O fixture de [recuperação anterior](RECUPERACAO_INGRESSO_R10.md) foi alterado:
a função registrada no Scheduler recupera o participante antes do evento.
O produtor só verifica que o futuro já foi resolvido e então aplica a entrada.

A matriz conserva três frequências (12/16/168 MHz), três entradas (IRQ, escrita
por alias estilo DMA, observação) e quatro posições (origem, antecipada, entre
conclusões e empate com conclusão 64), em baseline/candidato: 72 processos.

RAM completa, 17 registradores, contador, clock racional e snapshot público inteiro
coincidem em quatro fronteiras: antes da entrada, depois dela, no observador FIFO
e ao final. O teste passou a conferir também que o trabalho bruto não retrocede
na recuperação e cresce quando há replay de um prefixo positivo.

Os controles sem replay e sem sincronização de RAM continuam sendo detectados.
Um terceiro controle recompila somente Scheduler.cpp, omitindo a chamada do hook,
e religa o mesmo cliente ao mesmo grafo do Main e provedor nativo. O input é
recusado na asserção !future.token && done==expected, antes da mutação. Esse
controle demonstra que a recuperação não ficou escondida no callback do produtor.

Não é o controlador DMA STM32 completo: permanece uma escrita estilo DMA no
fixture fechado. O uso do Scheduler real prova o handoff nessa rota, não uma
lease geral sobre todos os modelos da aplicação.

## Testes do Core e construção

O novo SchedulerBeforeEventTest cobre quatro cenários: mutex disponível dentro
do hook/FIFO input-observador-CPU, evento de componente sem callback, exceção que
impede a ação e revogação/cobertura OtherInput. Foi executado em GCC; um Scheduler
privado sem a chamada do hook falha na asserção de ordem.

O alvo foi registrado no grupo hermético do CMake. Os sete CTests MSVC passaram:
access_interrupt, accepted_commit, input_domain, borrowed_access, command_queue_input,
prepared_inputs e before_event. Eles foram reconstruídos numa cópia do cache,
mantendo os artefatos Main já aceitos imutáveis.

O primeiro configure recusou o novo teste porque faltava classificá-lo no grupo
hermético; a classificação foi adicionada. Um fixture inicialmente deixava dirty
permanentemente preenchido; só seu executável foi interrompido e o fixture foi
corrigido. A verificação de hashes recusou um recibo de Main que capturara essa
versão anterior durante a compilação; seus objetos foram reaproveitados numa nova
cópia verificada. Uma tentativa de controle foi igualmente recusada quando seu
script mudou durante a execução. Nenhuma dessas tentativas recebeu aceite final.

O Main final é main-v3, com cache de desenvolvimento; não é build limpo. Os
clientes finais recompilaram cost e ingress, reutilizando quatro objetos de
clientes com flags/includes/fontes verificados. O provedor nativo de ingresso
anterior foi reutilizado por hash/closure, sem recompilação nativa nesta etapa.

Houve no máximo dois compiladores simultâneos nos testes independentes, um em
cada job; os builds do Main/CTests individualmente usam um. Nenhuma janela de
throughput foi executada. O coletor do PC permaneceu ativo, sem telemetria publicada.
Os headers pendentes CheckedMemoryStorage.hpp e AcceptedAccess.hpp continuam
como inputs arquivados e não foram incluídos neste commit.

## O que falta integrar

A Session/runtime ainda precisa registrar e compor os participantes reais,
recuperar antes dos acessos de controladores e consumidores, sincronizar versões
dos backings gerenciados e tratar falhas/retomada. Uma chamada global antes de
eventos não cobre automaticamente hooks de solver, comandos executados fora
da fila, depuração ou acesso bruto.

O planejamento só poderá adiantar uma janela quando houver prova sobre todos
esses produtores/observadores. Fontes desconhecidas exigem fallback; nenhuma
declaração fictícia foi instalada. Reset/coortes/soak, fontes/SDK/notices/CI e
distribuição continuam abertos, assim como as sete plataformas/fidelidade.

O contrato de velocidade continua global: 1 segundo real = 3 segundos virtuais
a 3x, frequências configuradas preservadas, modos 1/1,5/2/2,5/3/livre para MCU/
FPGA/CLP/áudio/gráficos, sem omitir amostras/eventos ou mudar timestamps virtuais.
O resultado anterior de cerca de 0,333x não foi medido novamente neste build.

## Evidência e reprodução

[Manifesto](execucao/r10-before-event-v1/manifesto.json) e
[ZIP textual](execucao/r10-before-event-v1/evidencias.zip): **289 entradas**,
SHA-256 `6f298a9ac28ac3abdef1381313f1d64a6596da59f5f90b68cbb23bad04a0f7d3`.
Conservam fontes próprios exatos, comandos, logs, recibos, traces completos em
hexadecimal e tentativas anteriores. Não incluem executáveis/objetos, SDK ou
telemetria. Dependem dos inputs identificados, não são distribuição autossuficiente.

Usar Python sem -O e diretórios novos; o publicador espera os nomes abaixo.
O provedor é o native-v2 da etapa de ingresso anterior, íntegro por hash.

```powershell
python -B engine/integration/qemu-static/build_avr_clock_editor.py --reference <configure-reference> --cache-root <cache-core> --output <workspace/main-v3>
python -B engine/integration/qemu-static/test_scheduler_before_event.py --output <workspace/gcc-unit-v2>
python -B engine/integration/qemu-static/test_scheduler_commit_main.py --core <workspace/main-v3/report.json> --borrowed-access --command-input --peripheral-input --before-event --output <workspace/ctest-v1>
python -B engine/integration/qemu-static/build_current_checkpoint_clients.py --ingress --core <workspace/main-v3/report.json> --reuse <clientes-anteriores/report.json> --output <workspace/clients-v1>
python -B engine/integration/qemu-static/test_live_auto_ingress.py --experiment <workspace> --native <native-report> --clients <workspace/clients-v1/report.json> --descriptor <descriptor> --output <workspace/campaign-v1>
python -B engine/integration/qemu-static/test_before_event_native_control.py --core <workspace/main-v3/report.json> --clients <workspace/clients-v1/report.json> --native <native-report> --descriptor <descriptor> --output <workspace/native-control-v2>
python -B engine/integration/qemu-static/publish_before_event.py --experiment <workspace> --native <native-report> --output <publicacao-nova>
```
