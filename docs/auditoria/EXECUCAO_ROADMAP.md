# Execução da proposta auditada

Atualização 01/01/2027: [status dos gates da auditoria](ATUALIZACAO_STATUS_20270101.md)
registra o link MinGW de `cpu_checked_dll_client` confirmado em build limpo.
R02 e os demais gates seguem abertos no escopo amplo.

R10: [exclusão contínua comum de CPU e checkpoint](EXCLUSAO_CONTINUA_GLOBAL_R10.md) aplica um portão em `CheckedCpuSession` durante `run/idle`: APIs síncronas reentrantes retornam `-EBUSY`, enquanto `requestExit` continua permitido. Teste MMIO validou checkpoint, IRQ e fechamento reentrantes; Core comum alcança todos os backends que passam por essa sessão. Memória compartilhada aceita runtimes do mesmo owner/domínio. FPGA/CLP precisam de leases equivalentes em seus drivers, e o fast path ARM ainda é experimental.

Critério global reforçado pelo usuário: a escala temporal e os ganhos de execução devem atravessar MCU/LQEMU/ESP32, FPGA, CLP/PLC, solver/gráficos, áudio e demais componentes temporizados. Um ganho local continua sendo evidência daquele domínio; só medições integradas de fator solicitado/atingido, timestamps e equivalência funcional contam como cobertura global. A matriz de fronteiras, fatores 1,00x–3,00x/Livre e gates de promoção está em [exclusão contínua global R10](EXCLUSAO_CONTINUA_GLOBAL_R10.md).

Verificação da implementação já existente, 01/01/2027: a extensão oferece os seis modos (cinco fatores fixos e Livre); `Scheduler::setRealTimeRate` define o pacing comum do tempo virtual e o modo `0` remove a espera de parede. `npm run test:simulation-speed` passou, incluindo formato/seleção, clocks medidos separadamente e reinício da amostra. `ctest -C Release -R plc_session_integration` passou: o teste compara rastros do PLC nos fatores 1, 1,5, 2, 2,5, 3 e Livre, incluindo troca de fator, com a referência temporal. O teste GHDL foi executado com o `ghdl.exe` existente fora do PATH padrão; `fpga_component_real_ghdl` passou. O fixture de FPGA real cobriu os fatores fixos e Livre, além de mistura FPGA+PLC nos seis modos, com timestamps/saídas esperados. Isso comprova infraestrutura comum e equivalência temporal delimitada para PLC e GHDL real; não comprova fator efetivamente atingido em todas as cargas, áudio/MCU integrados nem IRQ100k a 3x.

R10: [memória gerenciada compartilhada em LX6/LX7](MEMORIA_COMPARTILHADA_XTENSA_R10.md)
validou 48 processos Core-equivalentes. Dois runtimes compartilham RAM no mesmo
Scheduler/owner; o primeiro pode fechar enquanto o peer continua. Não é benchmark.
Segundo Scheduler/thread, rollback global, lifecycle nativo e cobertura de todos
os produtores permanecem abertos.

R10: [guardas repetidas no frame](GUARD_CHECKPOINT_FRAME_R10.md) reduz de oito
para zero as consultas de checkpoint no callback exclusivo: **1,973748x**,
+1,5003% pareado sobre invalidação agrupada (seis pares positivos, um negativo).
49 janelas adicionais, 14 estados completos/MMIO e 48 regressões passaram.
A omissão depende de reserva/exclusão contínuas e fica experimental; MPU/SMC
negativos ainda abertos. 3x e gates integrais permanecem ativos.

R10: [invalidação agrupada do frame](INVALIDACAO_FRAME_R10.md) chegou a
**1,961958x**, +2,9780% pareado sobre a combinação anterior (seis pares positivos,
um negativo). Mais 42 janelas de 1 s virtual e doze snapshots funcionais
Core-equivalentes; 48 regressões passaram. Frame/código executando no mesmo
trecho ainda não foi exercitado: mudança privada e experimental. 3x e auditoria
integral permanecem abertas.

R10: [frame básico de IRQ](FRAME_IRQ_R10.md) combina reuso da permissão e
cache de tradução física em RAM contígua. Sete pares, janela 1 s virtual:
**1,941369x**, +10,2036% sobre o mesmo candidato sem otimizar o frame e +12,0309%
sobre o provedor anterior. Dez estados completos/MMIO e 48 regressões passaram.
1.759.984 palavras por janela, sem fallback. MPU/dirty negativos ainda não foram
exercitados; manter privado. IRQ100k 3x, auditoria integral e plataformas
restantes continuam abertos.

R10: [entrada persistente + sincronização reutilizada](DONO_PERSISTENTE_R10.md)
atingiu **1,748643x**, ganho pareado **2,6227%** sobre chamadas públicas no mesmo
cliente/provedor fechado. Entrada isolada sem vantagem consistente; combinação
medida diretamente, 42 janelas em duas durações. Estado completo/MMIO e laço
ocupado iguais ao Core, controles de contexto/saída, 48 regressões, API 208 e
BusFault público/persistente passaram. Uma unidade nativa por variante, 721
reutilizadas. API 210 privada; sem promoção. 3x e auditoria integral abertos.

R10: o [perfil interno de exceções](PERFIL_EXCECOES_DOMINIO_R10.md) passou em
seis processos, duas cadências, com estado completo e MMIO iguais ao Core.
Sete unidades recompiladas por variante, 715 reutilizadas. Empilhamento e
tratamento de exceções são alvos relevantes junto das passagens run/idle/sync;
o scan do NVIC sozinho não explica todo o custo. Plano das próximas mudanças
e tentativas preservado. Diagnóstico apenas; o resultado confirmado continua
1,692973x no domínio fechado. Sem promoção, 3x e auditoria integral abertos.

Orientação transversal: aplicar ganhos também às outras funcionalidades com
condições válidas e evidência. O [registro reutilizável](../desempenho/REGISTRO_GANHOS_REUTILIZAVEIS.md)
fica vinculado ao README/visão geral para estudos futuros. O
[perfil do domínio](PERFIL_DOMINIO_R10.md) passou em seis processos e aponta a
chamada nativa inclusiva como próximo foco; não é nova medição de velocidade.
Snapshots atômicos/heaps já existentes no Scheduler foram conferidos antes de
propor outro cache. Ganhos, tentativas sem vantagem e limites ficam registrados.

R10: [MMIO do domínio sem saída intermediária](MMIO_DOMINIO_R10.md) atingiu
**1,692973x**, razão pareada **5,102399** sobre o Core no fixture fechado.
Mesma CPU/modelos/timestamps/snapshot integral; duas chamadas run por IRQ
viraram uma. Comparação direta: **19,06%**, mesmo executável/provedor. Laço
ocupado com grant 1.024, dois controles de IRQ/limite, BusFault, 48 regressões e
três processos da API 208 passaram. Export 209 novo, anteriores preservados.
35 janelas medidas. Sem reserva/rollback do domínio no produto; não promover.
Próximo: perfil do custo restante e integração das garantias. 3x segue aberto.

R10: [CPU e timer no mesmo domínio temporal](DOMINIO_CPU_TIMER_R10.md) mediram
**1,423660x**, razão pareada **4,306719** sobre o Core atual no fixture fechado.
Os mesmos modelos reais timer/RCC e firmware conservam RAM, registradores,
clock, snapshot integral e 20.006 acessos MMIO/timestamps. Deadlines reutilizados
acrescentaram 8,27%; BusFault real, dois controles e 48 regressões passaram.
56 janelas medidas. Sem integração com o Scheduler do produto, reserva geral
ou rollback dos modelos; não promover. Próximo: MMIO possuído/IRQ/deadline no
mesmo dono e, depois, reserva/recuperação conjunta. 3x e auditoria seguem abertos.

R10: [estado aceito agregado](ESTADO_ACEITO_IRQ_R10.md) implementado no piloto
gerenciado. A captura seletiva e o cache passaram por snapshots completos,
recuperação tardia de zero/uma unidade, três controles de metadados/epoch e
48 regressões v1. Ganho insuficiente: 0,330050x / razão 1,023830 em 28 janelas,
com variação do controle maior que esse ganho; ablação direta de 12 janelas
deu 1,032944. Não ativar no produto. Preservadas falhas de revisão incorreta
e saída seguida de retomada na sessão anterior; esta última segue aberta.
Próxima prova: CPU/periféricos no mesmo domínio temporal, reduzindo entradas
TCG e agendamentos. 3x e a auditoria integral continuam abertos.

R10: [perfil nativo da composição amortizada](PERFIL_NATIVO_IRQ_R10.md), seis
processos diagnósticos com duas cadências de amostragem; snapshots integrais,
RAM, clock e MMIO equivalentes. Consultas somam 220.033 de 340.091 despachos
(64,7%) em 200 ms virtuais; permanecem 80.038 entradas TCG. A próxima composição
deve reunir recibo de estado aceito versionado e redução das passagens unitárias,
com validade/invalidação e reserva causal explícitas. Falha da primeira
classificação TLS detectada pelos totais e corrigida na ferramenta. Pacote com
113 entradas textuais. Sem nova medição de throughput ou promoção; 3x e a
auditoria integral continuam abertos.

R10: [blocos de IRQ com custo amortizado](BLOCOS_AMORTIZADOS_IRQ_R10.md) reduziram
40.000 para **19.999 blocos aceitos**, com checkpoints abertos de 40.015 para
20.021. Comparação direta: **16,17% de ganho**, mediana **0,342118x**; 96 janelas
entre seleção/ablação, snapshot público completo no exclusivo e RAM/clock/MMIO
equivalentes. Recuperação dentro da nova entrada IRQ e controle de origem
corrompida passaram; regressão v1 com 48 processos no Main atual também passou.
O limiar 4 evita o checkpoint curto caro, preservando o gerador de fronteira
para composições futuras. Provedor privado, sem promoção; 3x e auditoria integral
continuam abertos.

R10: [diagnóstico do despertar IRQ](GARGALO_DESPERTAR_IRQ_R10.md) localizou as
60.011 execuções unitárias e testou o planejamento já no despertar. O nativo
executou duas unidades antes do MMIO, mas recusou esse prefixo; a restauração
preservou RAM/registradores/clock/MMIO. Seis processos diagnósticos, sem novo
throughput ou promoção. Alterar apenas o Core não reduziu as chamadas; próxima
composição exige rever a certificação nativa da instrução/fronteira e medir
captura/validação/TCG. Os componentes anteriores ficam preservados. Meta ativa.

R10: [falha pré-evento tratada no dono](FALHA_PRE_EVENTO_R10.md) substitui o término
abrupto do controle sem replay por pausa, entrada impedida, erro entregue ao
runtime e liberação nativa confirmada. Tratador opcional; propagação padrão
preservada. Main reconstruído, seis cenários GCC/controle e sete CTests MSVC.
IRQ100k atual: **0,328767x**, razão pareada **1,114212**, 28 janelas; equivalência
funcional e entrada tardia preservadas. Não é ganho atribuído à correção de erro,
nem promoção geral. 3x e os demais gates da auditoria permanecem abertos.

R10: [executor vivo no runtime gerenciado](RUNTIME_GERENCIADO_VIVO_R10.md)
compõe backings aceito/privado, publicação esparsa, contador agregado, IRQ/escrita
versionadas e recuperação pré-evento no CheckedRuntime real, em piloto fechado.
IRQ100k final: **0,326980x**, razão pareada **1,102541** sobre referência gerenciada
no mesmo provedor, 28 janelas. RAM/17 registradores/clock/MMIO equivalentes;
entrada tardia zero/positiva e controle sem replay validados separadamente.
Sem promoção geral; 3x, leases, coortes e demais gates continuam abertos. Meta ativa.

IRQ100k: [previsão sem efeitos e recibo nativo agregado](FRONTEIRA_IRQ_RECIBO_R10.md)
atingiram 0,357394x no protótipo exclusivo, razão pareada 1,214867 sobre a
referência. Passaram equivalência RAM/MMIO, conferência do recibo contra GDB/
clock/contador e recusa de R7 amostrado corrompido. 112 janelas medidas,
205 exports/ordinais preservados e um export privado adicional. Não houve
promoção; o gate de 1x e a meta 3x seguem abertos. A decisão é aproveitar o
recibo no executor nativo por fronteiras, sem ampliar o decodificador parcial.

Prioridade IRQ100k: o [plano de arquitetura para 3x](PLANO_IRQ_3X.md)
registra o contrato global confirmado pelo usuário, os modos de 1,00x a
3,00x e livre, e a decisão de priorizar o executor por fronteiras. Nas 28
janelas pareadas, teto 16 manteve cerca de 0,30x; quantum temporal maior
foi rejeitado na inicialização por escrita não aceita. Nenhum ajuste foi
promovido à produção. [Evidência textual verificada](execucao/r10-irq-quantum-v2/manifesto.json).
3x, a integração do novo executor e os demais gates continuam abertos.

R01/R08/R10: [memória gerenciada SAM3X PMC/PIO](MEMORIA_SAM3X_R10.md)
passou 48 processos/96 épocas no grafo atual do Main. Seis fatores, duas
origens, exclusivo/serviço e idle desligado/ligado preservam todos os traces
de PIO/IRQ/clock e a retirada dos leases. O provedor histórico permanece
vinculado por hash; não é rebuild ou aceite automático do ARM v9. Este
recorte fecha sua regressão gerenciada, sem benchmark, tempo futuro ou
certificação da Due completa. Os demais gates da auditoria continuam ativos.

R01/R06/R10: [memória gerenciada LX6/LX7](MEMORIA_XTENSA_R10.md) passou
24 circuitos independentes no grafo do Main atual. Seis fatores e duas
origens preservam tempos, I/O, despertar e retirada dos leases. O provedor
e os firmwares históricos permanecem vinculados por hash. Compartilhamento
gerenciado entre núcleos e regressão SAM3X continuam abertos; não houve
medição de throughput, aceitação futura ou encerramento da meta integral.

R01/R10: [memória encapsulada](MEMORIA_ENCAPSULADA_R10.md) migra as rotas de
arquivo da Session para armazenamento sem vistas cruas públicas. A autoridade
é publicada só para imagens inteiramente gerenciadas; legadas/mistas seguem
desconhecidas. Observação exige a dona e visão disponível, e revoga antes da
cópia. Passaram 192 processos GCC/MSVC, 23 controles, sete clientes positivos
e sete negativos, incluindo memória mista, leitura privada e desvio da rota
da Session. Main/seis CTests, 182 replays DMA, 28 HAL/DMA gerenciados, 56
épocas F411 e 32 Uno/Leonardo conservaram as referências. IRQ100k gerenciado
preserva RAM/MMIO em 56 janelas: razões medianas 1,0035/0,9991, aproximadamente
0,30x, sem ganho relevante. NativeCpu/solver/demais entradas, tempo futuro/
lotes, fatores sustentados, regressão gerenciada SAM3X/Xtensa, sete plataformas/
fidelidade, soak, UI real e fontes/SDK/notices/CI/distribuição permanecem
na meta integral ativa.

R01/R10: [prontidão da memória DMA](ENTRADAS_MEMORIA_DMA_R10.md) integra uma
consulta pura do barramento ao prazo dos periféricos. Só o controlador
guardado, vinculado, sem invalidações e na thread dona pode declarar sua
condição; os outros detentores de RAM ficam em produtor separado desconhecido.
Passaram 190 processos GCC/MSVC, 21 controles, 20 cenários de memória e o
runtime real com publicação limpa/recusa suja. Um quarto controle real detecta
a falsa declaração sobre os outros proprietários. Main/seis CTests, 182
replays DMA, 28 HAL/DMA com ambas as capacidades encaminhadas e 56 épocas de
editor preservam as referências. IRQ100k/56 janelas conserva RAM/MMIO:
razões medianas 0,9960/0,9945 e fatores candidatos 0,2958/0,3067x, sem ganho
demonstrado. Autoridade dos demais proprietários, NativeCpu, solver/entradas,
lotes/tempo real/fatores sustentados, sete plataformas/fidelidade, soak,
UI real e fontes/SDK/notices/CI/distribuição continuam na meta integral ativa.

R01/R10: [entradas dos periféricos STM32](ENTRADAS_PERIFERICOS_R10.md)
liga mutações reais à revogação e prepara prazos antes da sondagem privada.
RCC/timers/USART/DMA limitam a promessa; estado sujo permanece desconhecido.
Passaram 188 processos GCC/MSVC, 18 controles, seis CTests, 30 recusas de
mutação com estado igual, CPU ARM restaurada e duas sondagens no mesmo
runtime real. Três controles reais detectam guarda ausente, prazo ampliado
e falha indevidamente registrada. Os 182 replays DMA, 28 HAL/DMA F411 com
capacidade encaminhada e 56 épocas de editor conservam as referências.
IRQ100k/56 janelas conserva RAM/MMIO, com pequena piora observada: razões
medianas pareadas 0,9970/0,9875; fatores candidatos 0,2967/0,3056x.
Não há ganho, aceitação futura ou aumento de grants. Demais produtores,
lotes/tempo real/fatores sustentados, sete plataformas/fidelidade, soak,
UI real e fontes/SDK/notices/CI/distribuição permanecem na meta integral.

R01/R10: [entrada de comandos e aplicação aceita](ENTRADAS_COMANDOS_R10.md)
integra a fila real e o caminho direto da Session. Uma promessa contínua
opcional cobre apenas a condição vazia/sem aplicação, com revogação anterior
ao ingresso; a publicação comum conserva origem exata e recusa de promessa
antiga. Lotes em aplicação permanecem desconhecidos. Passaram 186 processos
GCC/MSVC, 15 controles, 400 corridas de ingresso, 200 de publicação e 18
processos ARM novos. Session real/objeto com guarda retirada: um positivo e
um negativo. Main/cinco CTests, 182 replays DMA/um controle e 56 épocas de
editor aprovados. IRQ100k em 56 janelas preserva RAM/MMIO e não mostra
diferença relevante: razões medianas 1,0036/0,9983; aproximadamente 0,30–0,31x.
Pacote textual/leitor conservam a evidência. Demais produtores, aceitação
temporal/lotes reais, tempo real/fatores sustentados, hardware/fidelidade,
soak, UI real e distribuição continuam na meta integral ativa.

R01/R10: [acesso à CPU durante reserva privada](ACESSO_CPU_RESERVADO_R10.md)
protege referências já obtidas à sessão, liga os dois construtores reais ao
produtor NativeCpu e mantém essa declaração desconhecida. A autorização é
explícita por chamada, vinculada à reserva/thread e revogada ao encerramento;
cancelamento/falha não impedem a restauração. Passaram 166 processos GCC/MSVC,
11 controles, Main/quatro CTests, 182 replays DMA/um controle e 56 épocas de
editor nas duas disposições do pacote local. IRQ100k preservou RAM/MMIO em
56 janelas: custo mediano observado de 0,63% no exclusivo e 1,16% no serviço,
com dispersão; segue aproximadamente 0,31x. Não é ganho de throughput nem
aceitação de tempo futuro. Pacote textual/leitor e controles conservam a
evidência. Domínio causal completo, lotes, desempenho sustentado, hardware,
soak, UI real e distribuição continuam abertos. Meta integral ativa.

R02/R03/R10: [decodificação com validação compartilhada](DECODIFICACAO_COMPARTILHADA_R10.md)
preserva as guardas públicas e todos os leitores de campos/IRQ/tempo,
reutilizando o envelope validado na composição privada. O experimento de
estruturas locais de IRQ não mostrou ganho relevante no Core e foi descartado.
O candidato selecionado passou 464 processos, 16 ABI e dois controles;
outra campanha passou 232 processos, oito ABI e 20.700 verificações de
buffers malformados/saídas. Perfil v9, 40 payloads e sete carregadores
congelados reconstruíram 722 unidades novas, sem reúso, com 2.178 dependências
e mesmos exports/ordinais/imports/recursos. Replay final, guardas, 48 sessões
SAM3X/96 épocas, Main/quatro CTests e 56 épocas de editor aprovados.
Na DLL reconstruída, 84 janelas indicam ganho de aproximadamente 7–11% no
custo de prefixo/checkpoint, mantendo estado e RAM completos. Outras 56
janelas IRQ100k não mostram ganho relevante; aproximadamente 0,31–0,32x.
Bundle local v9 validado sem SDK no PATH e sem mudar preferências globais.
Pacote textual e leitor independente recusam dois controles com hashes
renovados. Tempo futuro/lotes reais, IRQ100k/tempo real, fatores sustentados,
sete plataformas/fidelidade, soak e distribuição continuam abertos. Meta ativa.

R01/R10: [barreira de memória emprestada e DMA real](MEMORIA_EMPRESTADA_R10.md)
liga o registro de entradas ao barramento, adaptador STM32 e runtime do MCU.
A barreira continua fechada durante restauração/erro; o DMA verifica antes
de iniciar a operação. Não há espera ou chamada nativa sob locks do Core.
O produtor real permanece desconhecido até existir prazo demonstrável.
Passaram 148 processos GCC/MSVC, nove mutantes, 182 casos DMA com traces
iguais, um mutante do adaptador, quatro CTests e 28 épocas do editor.
Main recompilado com cache, 20 tarefas; pacote com 325 entradas textuais
e três recusas do leitor com hashes renovados. Em 56 janelas com a mesma
DLL v8, razões medianas Core atual/anterior de 1,0030/1,0117, com dispersão;
RAM completa e 20.006 acessos MMIO iguais. Não é ganho relevante ou solução
de IRQ100k: candidato em aproximadamente 0,31–0,32x. Cobertura dos demais
produtores, aceitação temporal, lotes maiores, desempenho sustentado,
plataformas/fidelidade, soak e distribuição continuam abertos. Meta ativa.

R01/R10: [domínio declarado de entradas](DOMINIO_ENTRADAS_R10.md) acrescenta
promessas revogáveis por produtor e prazo limitado pelos eventos quiet e
demais entradas da fila. CPU/memória são obrigatórias e callbacks ativos
exigem cobertura própria. Troca de callbacks, publicação, remoção e
invalidação cancelam o ticket; desconhecidos, promessas antigas e cobertura
ausente recusam a janela. Passaram 114 processos GCC/MSVC, seis mutantes,
66 cenários de domínio, 400 corridas de fontes e 30 processos nativos com
RAM completa, 17 registradores e relógio exato. Main recompilado com um
compilador, dois CTests e 28 épocas do editor aprovados; históricos iguais
em Livre, 1,00x–3,00x e troca. Publicadas 126 entradas textuais, leitor
independente e duas recusas semânticas com hashes renovados. Não habilita
tempo futuro ou lotes maiores em produção e não mede ganho de velocidade.
Cobertura dos produtores reais, aceitação temporal, IRQ100k, fatores
sustentados, sete plataformas/fidelidade, soak e distribuição continuam
pendentes. A meta completa permanece ativa.

R02/R03/R08/R10: [TB unitário na receita ARM e no runtime local](RECEITA_TB_UNITARIO_R10.md)
integra ao produto o candidato medido, preservando overrides e executor
alternativo e retirando a dica não consumida. Perfil v8 com 37 payloads,
1.735 entradas inventariadas e seis carregadores congelados reconstruiu
722 unidades novas, zero reúso e 2.178 dependências; 205 exports/ordinais,
imports e recursos preservados. Passaram 31 recusas de perfil/pacote,
232 processos funcionais, oito ABI GCC/MSVC, seis guardas positivas,
seis detecções de três DLLs quebradas e 48 sessões M3/SAM3X/96 épocas.
Main e IRQ recompostos; em 56 janelas, ganho pareado de 7,1–7,6% sobre v7,
com MMIO/RAM iguais, chegando a aproximadamente 0,30–0,315x. Bundle local
sem SDK no PATH, 28 épocas finais de editor e históricos preservados nos
fatores/Livre. Publicadas 1.193 entradas textuais, RAM completa e leitor
independente com duas recusas de estado/hashes transitivos renovados.
Preferências globais intactas; Native sem reúso, Main com cache de
desenvolvimento e VS Code simulado. IRQ100k, lotes/tempo futuro, fatores
sustentados, demais plataformas, hardware, soak/RSS e CI/licenças seguem
abertos. A meta completa continua em andamento.

R10: [IRQ100k atual e TB unitário privado](TB_UNITARIO_IRQ_R10.md) recompõe
os clientes sobre o Main atual. Em 56 janelas, Native v7 não melhora IRQ
contra v6: medianas pareadas 0,992/0,990 e aproximadamente 0,28–0,29x.
Doze perfis separam entrada/corpo/saída TCG: o corpo concentra o custo.
Um candidato privado pede diretamente TB de uma instrução nos grants
unitários, preservando flags, decrementer e todos os limites/verificações.
Uma unidade nova/721 objetos conferidos, mesmos 205 exports/ordinais.
Em outras 56 janelas, ganho pareado de 7,1–7,6%, com dispersão; chega
a aproximadamente 0,30–0,31x. Passaram 232 processos de estado completo,
oito de ABI GCC/MSVC, MMIO/RAM e controles de IRQ. Publicadas 799 entradas
textuais e RAM deduplicada; leitor independente e dois controles de
estado com hashes renovados. Produto/runtime continuam intactos; falta
receita fechada, rebuild sem reúso, promoção e demais gates da auditoria.

R02/R03/R10: [Core oficial e runtime ARM v7 no desenvolvimento local](RUNTIME_DESENVOLVIMENTO_F411_R10.md)
instala os bytes verificados do Main/DLL numa pasta versionada em `build/`.
Imports PE e execução dispensam SDK no PATH, preservando os requisitos
de runtime do Windows. Duas disposições passaram pelo fluxo IPC/editor;
o layout final passou sete positivos, um negativo e 28 épocas, com 8.414
linhas digitais e analógicas por canal iguais à referência. Fatores
1,00x–3,00x, Livre e troca preservam os históricos. VS Code simulado e
testes compilados reutilizados com hashes conferidos; Main com cache
de desenvolvimento, um compilador. Publicadas 59 entradas textuais,
leitor independente e duas recusas semânticas com hashes renovados.
Sem alteração de configurações globais ou publicação de binários/logs
do PC. Não mede throughput: IRQ100k, reserva temporal, CI/distribuição,
soak, UI real e demais plataformas continuam pendentes.

R02/R10: [captura numérica de CPU/common/DWT](CAPTURA_NUMERICA_CPU_R10.md)
preserva os hooks de save, todos os campos, formato público e decoder.
Passaram 470 processos funcionais, dois controles de corrupção e 7.008
comparações sintéticas de seções, incluindo FPU/MPU/timers/clocks. Em 300
janelas/100 trios, prefixo + Scheduler ficou 1,54–1,76 vez mais rápido que
v6; abertura perfilada caiu de 40,14 para 21,82 µs. Lotes de 16 ainda
perdem para chamadas unitárias. Receita v7 com 37 payloads reconstruiu
722 unidades novas, sem reúso, com 2.178 dependências, 205 exports/ordinais
e replay de 232 processos aprovado. Passaram 28 recusas de perfil/pacote.
Publicadas 2.285 entradas textuais e RAM completa; leitor independente
reconferiu os estados e recusou dois controles com fingerprints renovados.
Runtime instalado não promovido; IRQ100k, reserva/aceitação temporal,
lotes reais e demais gates da auditoria continuam abertos.

R10: [experimento de canal único para snapshot](EXPERIMENTO_STREAM_SNAPSHOT_R10.md)
passou em 470 processos funcionais, dois controles de corrupção e 292
cenários de erro de gravação/fechamento com saídas preservadas. Comparação
byte a byte com o produtor anterior; três variantes com uma unidade nova
e 721 objetos verificados, mantendo 205 exports/ordinais. Em 300 janelas,
a abertura perfilada caiu de 40,21 para 35,19 µs. Mais 90 janelas focadas
confirmaram ganho mediano de 12,5–13,7%, com dispersão; lote de 16 ainda
perde aproximadamente 2,8 vezes para chamadas unitárias. Candidato privado,
sem promoção ou mudança no fonte do produto; a próxima redução deve atacar
a captura da CPU. Publicadas evidências com RAM completa, leitor sem DLL
e dois controles semânticos com fingerprints renovados. IRQ100k, reserva,
aceitação temporal e demais gates continuam abertos.

R02/R10: [serialização direta do NVIC](SERIALIZACAO_NVIC_R10.md) conserva
todos os 512 vetores e o formato público, com o mesmo decoder/validações.
Passaram 470 processos funcionais, dois controles de corrupção e 1.196.032
combinações sintéticas de vetores. Em 300 janelas/100 trios, o caminho
prefixo + Scheduler ficou aproximadamente 3 vezes mais rápido que a captura
única anterior; abertura perfilada caiu de 129,02 para 40,44 µs. Lotes de 16
ainda perdem para chamadas unitárias. Receita v6 relocada reconstruiu as
722 unidades novas, sem reúso, com 205 exports/ordinais; replay de 232
processos passou. Corrigida a geração de caches Python no SDK pelos
descendentes do configure. Passaram 25 recusas de perfil/pacote. Publicadas
2.278 entradas textuais e RAM completa deduplicada; leitor independente
reconferiu os estados e recusou duas adulterações com fingerprints renovados.
Runtime instalado não promovido; IRQ100k e demais gates continuam abertos.

R02/R10: [captura com uma serialização](CAPTURA_UNICA_CHECKPOINT_R10.md)
retira a produção duplicada do snapshot sem alterar formatos, decoder ou
validações. Passaram 470 processos funcionais, dois controles de corrupção
e 24 recusas de perfil/pacote. Em 420 janelas/140 trios sintéticos, prefixo
+ Scheduler ficou aproximadamente 1,85 vez mais rápido que o checkpoint
anterior; abertura perfilada caiu de 243,58 para 128,65 µs. Lotes curtos
continuam mais lentos que chamadas unitárias. Receita v5 relocada reconstruiu
722 unidades novas, sem reúso, com 205 exports/ordinais; o replay do provedor
reconstruído passou em 232 processos. Publicadas 1.895 entradas textuais.
Não houve promoção ao runtime instalado nem nova medição de IRQ100k;
grants unitários, reserva/aceitação temporal e demais gates seguem abertos.

R10: [custo dos checkpoints](CUSTO_CHECKPOINT_R10.md) concluiu 560 janelas
pareadas, 66 processos funcionais GCC/MSVC e oito controles do comparador,
com RAM completa antes/depois, 17 registradores e cinco campos de relógio
iguais. No laço sintético, prefixo + Scheduler com lote de 16 teve razão
mediana 0,05723 contra chamadas unitárias: seria uma regressão severa.
Doze perfis públicos e 12 processos/204 amostras nativas isolaram abertura
de aproximadamente 245 µs, incluindo duas serializações de aproximadamente
112 µs cada; captura de RAM ficou perto de 4 µs. Prioridade passa a retirar
esse custo da captura frequente preservando o formato/validações/oráculo.
Publicadas 1.372 entradas textuais; grants e provedor de produção intactos.
Não há nova medição de IRQ100k nem aceite de lotes reais ou demais gates.

R01/R04/R10: [commit no instante já aceito](COMMIT_NO_INSTANTE_ACEITO_R10.md)
acrescenta promoção e retirada do fence sob a mesma reserva de acesso.
Interrupções emprestadas são drenadas fora do mutex e o ingresso é
revalidado antes do participante. Recusa/exceção conserva aborto obrigatório;
o método não avança tempo nem certifica domínio de entradas futuras.
Passaram 82 processos GCC/MSVC, 280 cenários, 4.000 disputas de ingresso,
18 composições nativas de promoção/recusa/exceção; três implementações
deliberadamente incorretas foram rejeitadas.
Main recomposto, dois testes CTest e 18 processos/32 épocas de gráficos
preservaram os históricos da referência. Publicadas 162 entradas textuais.
O driver continua com grants contínuos unitários: reserva de domínio,
aceitação de tempo futuro, lotes/ganho IRQ100k e demais gates seguem abertos.

R01/R04/R10: [interrupção por acesso ao estado aceito](INTERRUPCAO_ACESSO_ACEITO_R10.md)
faz o acesso bloqueante solicitar o callback de interrupção fora do mutex,
antes de aguardar a restauração. A consulta não bloqueante continua apenas
cancelando o ticket. Passaram 60 processos funcionais GCC/MSVC, incluindo
140 cenários novos e 30 processos nativos, mais dois controles negativos,
dois processos do Scheduler geral e o CTest na configuração oficial.
Seis probes nativos foram interrompidos antes de 64 milhões de ciclos;
aborto/replay preservaram RAM, registradores e relógio conferidos. Main
recomposto e 18 processos/32 épocas de gráficos conservaram os históricos
da referência. Publicadas 139 entradas textuais. Não há medição de ganho
IRQ100k nem aceitação de tempo futuro; reserva contínua, aceitação atômica,
lotes e os demais gates da auditoria permanecem abertos.

R10: [IRQ100k no Core atual e no provedor reconstruído](CUSTO_IRQ_CORE_ATUAL_R10.md)
passou em 56 janelas pareadas, MMIO/RAM iguais e controles negativos.
Razões medianas de 1,001582 no exclusivo e 1,001176 no serviço, com
dispersão: não há ganho prático demonstrado; IRQ100k segue em 0,28–0,29x.
Seis processos de amostragem do Core e 12 nativos foram separados da
medição de throughput. `cycles` representou aproximadamente 1,25–1,93%
do tempo estimado de `pump` no exclusivo; não se removeu sua validação nem
se criou API para esse ganho pequeno. O caminho de fatias de uma instrução
continua prioritário. Reserva contínua/aceitação atômica/lotes e os demais
gates da auditoria permanecem abertos. Publicadas 128 entradas textuais.

R02/R10: [replay do checkpoint público na receita nativa](REPLAY_CHECKPOINT_PUBLICO_R02.md)
integra 23 alterações fechadas ao perfil anterior, com 34 payloads na
combinação e launcher/carregadores congelados em pacote de 1.720 arquivos.
A cópia relocada reconstruiu as 722 unidades, sem reutilizar objetos, com
configuração/geração novas e 2.177 dependências conferidas. Mantiveram-se
205 exports/ordinais, imports/recursos e ausência dos comandos privados.
Passaram 160 processos na DLL reconstruída: 146 comparações de estado/RAM
e 14 guardas de exceção/stack/vetor, mais 17 recusas de pacote/overlay.
Publicadas 220 entradas textuais; SDKs/fontes de configuração seguem
externos e explícitos. CI limpo/distribuição/notices, integração de lotes,
ganho de IRQ100k e demais gates da auditoria continuam em andamento.

R02/R10: [composição sem comandos privados](CHECKPOINT_SEM_GANCHOS_R02.md)
retira os três ganchos diagnósticos de relógio/checkpoint/SysTick e os
helpers de teste do ptimer, mantendo as APIs v1/v2 e os 205 exports.
Passaram 192 processos GCC/MSVC; os 24 testes dos comandos privados ficam
no perfil diagnóstico anterior. As 138 observações públicas e hashes de
RAM coincidem com o aceite congelado. Seis unidades recompiladas e 716
objetos reutilizados. Main/editor anteriores foram verificados e reutilizados,
sem nova execução. Receita independente, build completo/CI/distribuição,
integração de lotes/ganho e os demais gates continuam abertos.

R10: [barreira nos helpers de exceção](BARREIRA_HELPERS_EXCECAO_R10.md)
protege operações de stack/vetor que usavam address_space sem passar pelo
caminho traduzido. Passaram 208 processos: 194 anteriores, 12 casos
de stack/frame/vetor em MMIO nas APIs v1/v2 e dois controles sem barreira.
Aborto recuperou RAM, registradores/xPSR e relógio, preservou parada
e terminou com RCU drenado. Cinco unidades nativas recompiladas, 717
objetos reutilizados e os mesmos 205 exports. Esse perfil experimental
não amplia grants, não aceita tempo futuro no Scheduler e não mede ganho
de IRQ100k. A auditoria integral permanece em andamento.

R10: [commit de prefixo anterior ao MMIO](PREFIXO_CHECKPOINT_R10.md)
acrescenta capacidade v2 opcional, mantendo a API v1 e os 205 exports.
Passaram 194 processos GCC/MSVC: 54 anteriores, 120 diferenciais com RAM,
registradores/xPSR, tempo e trace MMIO iguais, 14 guardas e seis controles
negativos. STM com escrita parcial em RAM, código/alias gravável e mudanças
de SP/sistema recusam e mantêm aborto/replay. Quatro unidades nativas
recompiladas e 718 objetos reutilizados. Main oficial e gráficos do editor
continuam no gate de regressão descrito na evidência. Esta capacidade não
aceita tempo futuro no Scheduler, não amplia grants e não mede IRQ100k.
Reserva integral, aceitação atômica, lotes maiores e demais gates da
auditoria continuam abertos; a meta permanece ativa.

R01/R04/R10: [barreira para acesso aceito durante probes](ACESSO_ACEITO_SCHEDULER_R10.md)
protege synchronized/trySynchronized por opt-in antes de CPU/RAM privadas.
Leitor/escritor cancela o ticket, espera restauração ou recebe recusa;
falha mantém a barreira e permite retry. Renovação não passa à frente de
acessos pendentes. Passaram 166 processos GCC/MSVC: os 138 anteriores,
dois de dez cenários de acesso, 24 nativos com RAM/16 registradores/clock
comparados e dois mutantes novos. Onze unidades por compilador na base;
refinamento recompila duas e reutiliza nove por closure. Main recompilado,
32 épocas/18 processos no editor conservaram históricos do aceite anterior.
Publicadas 221 entradas textuais, máximo de dois compiladores simultâneos,
sem rebuild nativo/benchmark ou mudança de grants. Não cobre outros mutexes
ou aliases brutos, nem aceitação atômica/reserva contínua completa. Integração
de lotes/ganho, IRQ100k, sete plataformas/fidelidade, lifecycle, velocidades
e soak globais e SDK/fontes/notices/CI/distribuição continuam pendentes.
A meta integral permanece ativa.

R07/R09: [tempo Arduino e gráficos no editor](AVR_TEMPO_ARDUINO_EDITOR_R07.md)
executa sketch Uno/Leonardo com main/init originais, digitalWrite/delay/
micros/millis e sem injeção de SRAM. Acrescenta a família MUL de seis
instruções, com 3.538.944 casos por compilador, dez mutantes detectados e
88 testes Engine por compilador. Main oficial reconstruído, TypeScript
com noEmitOnError e fluxo de captura/ACK de produção passaram 16 processos
positivos/32 épocas e dois negativos de firmware. Comparadas 40.032 linhas
digitais e por canal analógico (quatro canais), prefixo de 25 ms a 20 µs,
nos seis fatores e troca, com Stop/Start e provedores GCC/MSVC. Retenção
parou em 20,46 ms; consumo paginado superou o ring de 1.024 sem lacunas.
Publicadas 78 entradas textuais; máximo de dois compiladores simultâneos.
Sem benchmark, main GCC ou precisão física. Demais gates de corpus/placas,
USB, IRQ100k, velocidades globais/misto, lifecycle/soak e distribuição
continuam abertos. A meta integral permanece ativa.

R07: [startup original do Leonardo com USB desconectado](AVR_USB_STARTUP_R07.md)
acrescenta registradores de controle USB/PLL, lock nominal de 80.000 ciclos,
SBIC/SBIS em fases de 1/2/3 ciclos e SBI/CBI restritos a DDR/PORT. O Core
negocia planejamento v2 e conserva fallback v1, testado com DLL histórica.
SDK, main/init e objetos USB originais preservados. Passaram 87 testes
Engine por compilador, 56 circuitos do framework/112 épocas nos seis
fatores e troca, em duas origens, oito contratos USB, 12 regressões selecionadas,
quatro negativos de circuito, seis compatibilidades/GPIO e 12 mutantes USB
com dois positivos. Leonardo: 24 regiões/21 IRQs; Uno: 14/14. Publicadas
159 entradas textuais; um compilador por vez. Sem host, enumeração,
endpoints, FIFO ou precisão física do PLL. Não mede throughput nem encerra
o corpus/boot completo, sete plataformas/fidelidade, IRQ100k/velocidades
globais/soak, lifecycle, reserva/aceitação de lotes ou distribuição.
A meta integral permanece ativa.

R10: [preparação limitada a uma unidade](PREPARACAO_LIMITADA_IRQ_R10.md)
testa uma candidata privada que conserva deadlines, peers/lockstep, relógio
global e finalização, evitando o orçamento grande antes do limite efetivo.
Recompiladas três unidades/719 reutilizadas, sem modificar produto, SDK,
ABI pública ou grants. Em 56 janelas IRQ100k, todas com 10.000 IRQs,
mediana pareada −1,486% no exclusivo (3/14 mais rápidos) e +1,034% no serviço
(10/14), com dispersão. RAM completa e quatro controles passaram no fixture;
afinidade restaurada e plano de energia preservado, sem compilação/profiling
durante a medição. A candidata não foi promovida e não recebeu rebuild/corpus
completos. Publicadas 81 entradas textuais; ZIP SHA-256
`7d4c84e9e90e65ca932a2368c4020a60a3cf2f35d7943b642090b3410b0f1ba6`.
Preparação limitada não resolve o gargalo. Reserva/rollback para lotes
contínuos, IRQ100k em tempo real, sete plataformas/fidelidade, lifecycle,
soak/RSS, SDK/fontes/notices/CI/distribuição e velocidades globais seguem
abertos. A meta integral permanece ativa.

R02: [reconstrução ARM com runtime do SDK restaurado](SDK_RUNTIME_REBUILD_R02.md)
compõe 61 archives assinados/17.970 arquivos com o bundle de 14 payloads,
sem mudar esses fontes nativos. O perfil explícito confere inventário completo
e Python dentro do SDK; dez recusas de runtime e dez do bundle passaram.
Foram copiados/conferidos 11.214 fontes de configuração e recompiladas
722 unidades, sem objetos nativos anteriores, com dois jobs. Seis headers,
2.090 descritores, 287 comandos de geração, 632 saídas e 1.427 grafos foram
conferidos. Preservados 203 ordinais mais lookup 204, 22 imports e recurso;
religação legada conserva 203 exports. Passaram 706 processos funcionais,
incluindo referências/ABI malformada, e 28 épocas do editor com históricos
HAL iguais. Clientes/Core foram reutilizados por hash; não houve rebuild
global do aplicativo nem medição de throughput. Publicadas 751 entradas
textuais. A sondagem do Python/PE e os comandos/dependências nativos deixam
de usar workspace/MSYS2 antigo; rastreamento completo de arquivos/processos
continua pendente. Python de geração, provisionamento/GPG/keyring e SO ainda
são externos. SDK por fontes, notices/licenças, confiança/bootstrap, CI e
distribuição, sete plataformas/fidelidade, lifecycle, soak/RSS, IRQ100k e
velocidades globais permanecem abertos. A meta integral continua ativa.

R10: [prova de parada antes de MMIO](RENDEZVOUS_MMIO_R10.md) implementa probe privado antes da contabilização/callback, usando restauração nativa de PC/estado/decrementer. Passaram 164 processos: 96 positivos/68 negativos, oito padrões Thumb, 16/12 MHz e exclusivo/serviço de um core. Incluem writeback, IT, STM/LDM, leitura com efeito, IRQ com MMIO pendente e prazo no meio do bloco ALU; estados/flags/clock e RAM final coincidiram com referência. Ignorar a restauração, admissão ou prazo foi recusado. No fixture base, chamadas run caíram de 44 para 10, sem medição de throughput. Uma unidade nativa/721 objetos reutilizados, um export privado; não integra Scheduler ou muda grants/ABI tables/provider de produção. Publicadas 175 entradas textuais. Capability por instância e planejamento de fronteiras/entradas no Core continuam necessários; demais gates integrais e a meta permanecem abertos.

R10: [guarda de contabilização preparada](CONTABILIZACAO_PREPARADA_R10.md) testa uma cópia privada que evita atualização repetida somente com CPU única ativa e nenhuma instrução pendente. Uma unidade compilada/721 objetos reutilizados, quatro traces MMIO/RAM iguais, sete corrupções e quatro firmwares incorretos recusados. Em 56 janelas/14 pares por caminho, medianas pareadas +0,60% exclusivo/+0,68% serviço, somente 8/14 pares favoráveis e dispersão alta. Não promovido; fonte/provider/perfil v2 de produção intactos. Publicadas 80 entradas textuais, sem binários/terceiros/PC logs. Não houve corpus completo ou prova de transições/concorrência geral. IRQ100k segue perto de 0,30x; rendezvous antes de MMIO, plataformas/fidelidade, fatores globais, lifecycle/soak e distribuição/licenças/CI permanecem abertos. A meta integral permanece ativa.

R03/R09: [HAL F411 e instrumentos pelo editor](F411_HAL_EDITOR_R03.md) valida HAL→GPIO→HAL→GPIO no mesmo componente e main real: sete fatores/troca, 28 épocas e 14 capturas HAL. Os prefixos de 12 ms preservaram 601 linhas cada, hashes digitais/analógicos iguais, timestamps/níveis comparados e cauda digital fechada em Stop. ELF GPIO no lugar do HAL foi recusado por ausência das bordas. TypeScript final aprovado com noEmitOnError; tentativas de passo pausado, inferência de tipo e paths curto/longo preservadas separadamente. Core e DLL v2 reutilizados por hash, sem nova compilação C++ ou alteração de produção. Publicadas 33 entradas textuais. Não lê clock/RAM via IPC nem mede throughput; corpus/fidelidade/placa, IRQ100k, plataformas, lifecycle terminal, soak e distribuição/licenças/CI continuam abertos. A meta integral permanece ativa.

R03/R09: [F411 experimental no editor](F411_EDITOR_R03.md) integra paleta/comando, 36 GPIOs CE, firmware ARM pelo serviço e projeto portátil. Factory valida CPU/memória; adaptador DMA vincula o descritor exato antes de abrir o backend. Core principal incremental recompilou duas unidades e reutilizou 85 objetos; a DLL ARM v2 de 722 unidades foi preservada. Passaram cinco suítes, três compilações TypeScript, sete processos/14 épocas nos fatores e troca, 56 transições GPIO, navegador com bundles reais e regressões SAM/AVR com providers compatíveis. Provider AVR histórico falhou no Leonardo também no main anterior; tentativa preservada. Publicadas 60 entradas textuais, sem binários/terceiros/PC logs. HAL/clock/histórias nesta rota, fidelidade/placa, IRQ100k/throughput, lifecycle terminal, plataformas, soak global e distribuição/licenças/CI seguem pendentes. A meta integral permanece ativa.

R02: [pacote de replay do perfil próprio v2](PACOTE_REPLAY_PROPRIO_R02.md) congela driver, carregador e cinco fontes com o pacote v8 intacto em 1.680 arquivos catalogados. Original e cópia relocada com espaços preservaram o manifesto; dez controles recusaram adulteração, schema, jobs/O e destinos inválidos antes do compilador. Corrigido texto esperado de O no runner; séries preservadas. O build executou fora do repositório e recompilou 722 unidades sem objetos nativos antigos, com 2.161 dependências fora da árvore original, seis headers/2.090 descritores/287 comandos novos e 632 saídas/1.427 grafos. Preservados 203 exports, 22 imports e recurso Windows; os 147 processos passaram com a DLL reconstruída. O prebuild agora identifica a composição de receita-base e perfil; carregador relocável exige bytes iguais. Publicadas 203 entradas de metadados/fontes próprios/logs, sem pacote de terceiros, binários/SDK/stdout de compilação/PC logs. SDK/configuração/runtimes continuam externos; não é aprovação de checkout/CI/máquina independente, distribuição ou licenças. DLL instalada intacta, sem nova medição de throughput; R02 e demais gates integrais permanecem abertos. A meta permanece ativa.

R02/R10: [guarda atômico para fila de CPU vazia](FILA_CPU_VAZIA_R10.md) evita BQL/mutex somente quando a fila não tem trabalho; preserva o processamento normal da fila pendente. Uma unidade recompilada/721 reutilizadas, 203 exports/22 imports/recurso iguais. MMIO/RAM, sete corrupções de trace, quatro firmwares incorretos e 147 processos passaram. A sonda separada passou 32 casos legacy/rational × exclusivo/serviço × quatro modos × grants zero/um, com oito chegadas por outra thread após a consulta e oito controles negativos. Em 56 janelas, ganho mediano pareado de 1,92%/1,51%, com medianas melhores nos dois blocos e 12/14 e 10/14 pares melhores; taxa ainda perto de 0,30x. Incorporado o guarda no fonte próprio e perfil fechado v2 de cinco arquivos, com 13 controles e dez de compatibilidade v1; seus payloads coincidem com a candidata medida, sem alegar novo build limpo v2. Publicadas 288 entradas, sem binários/corpos de terceiros/PC logs. DLL instalada intacta; IRQ100k em tempo real e demais gates integrais continuam abertos. A meta permanece ativa.

R02/R10: [reconstrução com recuperação e cache de 64 MiB](ATUALIZACAO_FONTES_PROPRIOS_R02.md) integra quatro fontes próprios por perfil fechado, mantendo o pacote v8 intacto. Passaram dez controles e relocação; configuração/geração novas, 2.161 dependências e 722 compilações sem objetos nativos reutilizados. Preservados 203 exports, 22 imports e recurso Windows. Passaram 147 processos, 12 comparações de serviço, MMIO/RAM, sete corrupções de trace e quatro firmwares incorretos. O compromisso privado caiu para cerca de 86–88 MiB. A medição de 56 janelas encontrou queda pareada de 0,55% no exclusivo e 1,49% no serviço, cerca de 0,29x: sem alegação de correção de desempenho ou explicação causal de 1,71x. Corrigida consulta de recurso em relatório incremental sem repetir a compilação; resultado parcial preservado. Publicadas 258 entradas textuais, sem binários, corpos de terceiros ou recursos brutos/PC logs. A DLL instalada permanece intacta; R02/R10 e a meta integral continuam abertos.

R02/R10: [orçamento ARM de cache TCG](ORCAMENTO_CACHE_ARM_R10.md) incorpora tb-size=64 nos dois bootstraps próprios, após candidata com uma unidade recompilada/721 reutilizadas. Doze processos comparativos reduziram o compromisso privado em mediana 961,934 MiB; residência é outra grandeza. Passaram 147 processos do corpus, MMIO/RAM e sete controles de trace/quatro firmwares incorretos. Em 56 janelas IRQ100k não apareceu regressão consistente; taxa continua perto de 0,31x. Pressão em 32.760 blocos por passagem preservou R0/RAM/PC/checksum: diagnóstico de 1 MiB reciclou 18 vezes por passagem, 64 MiB não; três programas incorretos foram recusados. Contador só em DLLs diagnósticas. Publicadas 264 entradas; fonte incorporada, DLL instalada e pacotes congelados preservados. Recipe/distribuição atualizada, Xtensa, soak integrado e demais gates integrais continuam abertos; a meta permanece ativa.

R01/R10: [mil reaberturas de binding com peer](MIL_REAPERTURAS_SERVICO_R10.md) passa seis casos GCC/MSVC × normal/fronteira/exceção, 6.000 reaberturas e 6.006 sessões com peers. Gerações, MMIO/registradores, sentinela de RAM do peer, liberação de Flash, wrappers antigos, close ocupado e owner/tempo foram conferidos; restart terminal é explicitamente recusado. Defaults antigos de 65 sessões passaram e oito controles negativos foram recusados. Handles constantes nas amostras; memória privada variou de −0,094 a +1,609 MiB sobre base de aproximadamente 1 GiB comprometido, com cerca de 19 MiB residentes. Preprocessamento confirmou definição-base TCG de 1 GiB sem tb-size explícito; orçamento menor ainda não foi testado. Publicadas 27 entradas e um recibo, sem dados brutos de recursos/PC logs. Não equivale a mil restarts/unloads/ciclos completos da aplicação; demais gates integrais continuam abertos. A meta permanece ativa.

R10: [LTO na fronteira ARM](LTO_FRONTEIRA_NATIVA_R10.md) recompila sete unidades próprias por variante, preservando fontes, verificações e grants. Seis traces MMIO/RAM coincidiram com a canônica; quatro firmwares incorretos e sete controles foram recusados. Em 56 janelas, a mediana pareada ficou −0,291% no exclusivo e +0,358% no serviço, com dispersão e medianas LTO piores nos dois blocos de cada caminho. Não houve promoção ou corpus completo da candidata. Erro de campo duplicado no runner foi corrigido; build anterior preservado e reutilizado com comandos/dependências/respostas conferidos, sem repetir compilação. Publicadas 106 entradas textuais, sem binários/terceiros/PC logs. IRQ100k em tempo real e demais gates integrais continuam abertos; a meta permanece ativa.

R09/R10: [sustentação FPGA/áudio e recursos](SUSTENTACAO_FPGA_AUDIO_R10.md) mede 120 s por caso no main real: 360,125 s virtuais a 3x (taxa 2,999998x) e 832,129 s em Livre (6,931994x), com 59.370.790 amostras validadas no total. Publicados agregados Core/GHDL; Core cresceu +1,047 MiB privados em 3x e +0,164 MiB em Livre, sem conclusão de ausência de vazamento. Monitor posterior grava journal privado com flush/fsync; controle observou duas linhas antes do relatório final e confirmou oito ao terminar. Dezesseis entradas textuais, sem dados brutos de recursos/PC logs. Não cobre Node/GUI, circuito completo ou soak prolongado; IRQ100k, lifecycle, plataformas e distribuição/licenças/CI seguem abertos. A meta permanece ativa.

R09/R10: [consulta limitada Core/GHDL](CONSULTA_LIMITADA_FPGA_R10.md) incorpora 128 consultas acquire com YieldProcessor antes da espera Windows, preservando protocolo/fallback/watchdog. A mediana pareada do transporte isolado melhorou 9,102x em 28 janelas. No main real, o fixture FPGA/áudio acompanhou 3x (mediana 3,000x) e atingiu 7,581x em Livre; são janelas curtas, sem aceite global. Passaram 14 casos mistos com todos os hashes completos da referência, quatro RTLs incorretos, dois firmwares incorretos, arena MSVC/GCC, compatibilidade com VPI antigo e sete casos IPC. Dois fontes exatos foram incorporados; builder normal e recibo do par conferidos, runtime instalado preservado. Publicadas 129 entradas textuais. IRQ100k, causalidade histórica, soak/RSS, plataformas/fidelidade, lifecycle e distribuição/licenças/CI continuam abertos; a meta permanece ativa.

R09/R10: [cadência sustentada FPGA/áudio](CADENCIA_FPGA_AUDIO_R10.md) mede 26 processos/78 janelas curtas no executável principal real, separando a partida. Com o intervalo calculado pela extensão, o FPGA sem áudio acompanhou 1–3x e chegou a mediana 8,107x em Livre; com aquisição a 48 kHz, as medianas ficaram entre 1,001x e 1,484x. Foram lidas 1.327.616 amostras nessa campanha com sequência/timestamps exatos e sem perdas detectadas. Perfil separado não aponta solver dominante; faltam isolar fronteiras FPGA, eventos e transporte. Sem otimização de produção ou aceite de 3x global; publicados 63 textos com snapshots por execução. IRQ100k, hardware, lifecycle, soak/RSS e distribuição/licenças/CI continuam abertos. A meta permanece ativa.

R02/R09: [par Core/VPI no build](PAR_CORE_VPI_R02.md) inclui o módulo no build agregado/F5, registra hashes de binários e nove fontes FPGA e verifica o par antes/depois do staging. Dez controles passaram. Uma montagem incremental do executável principal real reutilizou 80 objetos com opções iguais e compilou as cinco unidades adicionais; VPI veio do builder normal, em layout com espaços. Sete cenários IPC com o cliente/resolvedor da extensão preservaram um prefixo comum de 4.096 amostras por cenário, leitores iguais, retenção, pausa após ACK e cauda de Stop. O resolvedor normal do Core selecionou o mesmo executável. Publicadas 57 entradas textuais e um sidecar, sem binários/terceiros/PC logs. Não houve instalador completo, GUI ou substituição do runtime instalado. R02/IRQ100k/3x sustentado e demais gates seguem abertos; a meta permanece ativa.

R09/R10: [notificações Core/GHDL](NOTIFICACOES_FPGA_R09.md) trocam as esperas periódicas por dicas de despertar no Windows, mantendo contadores, protocolo, timeout e fallback. Em 28 janelas, a mediana pareada do transporte isolado foi 201,001x; não é fator do circuito. O primeiro processo misto passou de 156,95 s para 2,11 s observados, incluindo ciclo de vida. Passaram 14 cenários exclusivo/serviço nos fatores/troca, com todos os hashes da referência preservados: 540.974 amostras de áudio por leitor, 112.714 linhas de cada instrumento, 56 retenções e cauda fechada. Oito regressões com VPI anterior e doze casos de watchdog passaram em GCC/MSVC. Builds incrementais, VPI privado e DLL ARM preservada; o aplicativo ainda precisa empacotar Core/VPI juntos. IRQ100k continua perto de 0,28x. Publicadas 174 entradas textuais, sem binários/headers de terceiros/PC logs. Interface, som ao vivo, 3x sustentado, soak e demais gates seguem abertos; a meta permanece ativa.

R09: [áudio e instrumentos no circuito misto](AUDIO_MISTO_NATIVO_R09.md) passa o primeiro cenário serviço/F411/CLP/GHDL em Livre: 38.641 amostras a 48 kHz, 8.051 linhas de osciloscópio e 8.051 de analisador, quatro retenções, leitores de áudio iguais e Stop com bytes preservados/cauda fechada. O firmware sem eco foi recusado e a regressão sem MCU passou. Preservadas quatro épocas, incluindo a cauda ainda aberta da rodada intermediária. O caso final levou 156,95 s reais para 805 ms virtuais, incluindo ciclo de vida/ACKs; não há aceite de throughput. O próximo alvo é isolar as esperas de polling Core/GHDL, sem alterar o tempo virtual. A matriz completa de fatores, interface/monitor, coortes/reinícios e demais gates continuam abertos. Publicadas 63 entradas textuais; a meta permanece ativa.

R10: [reutilização da posição contabilizada](CONTABILIZACAO_POSICAO_R10.md) foi testada em cópia privada, sem remover consultas ao provedor ou alterar fronteiras. MMIO/RAM coincidiram nos quatro processos instrumentados, quatro firmwares incorretos foram recusados e sete controles do comparador passaram. Em 56 janelas MSVC, as razões pareadas tiveram mediana +1,70% no exclusivo e −0,47% no serviço; ambos pioraram no segundo bloco. A candidata não foi incorporada ao produto. Preservadas 89 entradas textuais, sem binários, terceiros ou telemetria privada. A regressão IRQ100k e os gates integrais permanecem abertos; a meta segue ativa.

R10: [sequência MMIO IRQ100k](TRACE_MMIO_IRQ_R10.md) compara seis processos exclusivo/serviço com guarda de pump desligada, ligada e padrão. As 20.006 escritas Core, incluindo ordem e timestamps, e toda a RAM em 100/200 ms coincidiram. O oráculo exige configuração e limpezas TIM2 completas a cada 10 µs; sete controles negativos rejeitam alterações, perdas, duplicação e reordenação. Build diagnóstico MSVC reutiliza objetos aceitos; não muda produção nem mede ganho de velocidade. O fixture não lê MMIO, não cobre MMIO interno do provedor nem trace completo de IRQ. As duas tentativas anteriores foram preservadas. IRQ100k em tempo real, causalidade histórica, fatores globais, hardware, lifecycle, soak/RSS e distribuição/CI/licenças seguem abertos. A meta permanece ativa.

R02: [revisão de grants e escolhas](REVISAO_NOTICES_R02.md) reproduz a triagem anterior nos mesmos 2.161 arquivos e preserva seus bytes/DLL. Esclarece 100 declarações MinGW vinculadas ao DISCLAIMER.PD e registra BSD-2-Clause para dez arquivos libfdt com hashes fixados, preservando os avisos na prévia privada. Outras 116 entradas agora explicitam GPLv3-or-later com GCC Runtime Library Exception 3.1 e continuam em revisão. A fila passa de 641 para 531 no mesmo escopo; 119 expressões pendentes incluem as 116 GCC e três Linux-syscall-note. Passaram 17 testes do classificador e sete controles da política. A correção de espaços externos em SPDX foi preservada como tentativa. Publicadas 17 entradas textuais, sem prévias/corpos de terceiros. Não houve nova compilação/corpus, promoção ou ganho de runtime. Revisão semântica/condições, notices/entrega, bootstrap/CI, variantes e gates integrais seguem abertos. A meta permanece ativa.

R02: [notices vinculados à DLL medida](NOTICES_ARTEFATO_R02.md) usa relink diagnóstico equivalente à referência fora de três metadados PE declarados, com LOAD inputs idênticos. Vincula 722 unidades, 265 membros nativos, 776 membros de 21 archives SDK, três objetos de startup e 2.161 dependências. Nove pacotes contribuem com membros/startup e outro fornece apenas headers nas entradas medidas. O recurso próprio tem origem resolvida. A triagem deixou 641 entradas para revisão (276 incertas, 206 de herança, 146 geradas e 13 expressões); o escopo não permite subtrair as antigas 247 pendências. Passaram 15 controles e os 11 testes existentes do classificador. Foram preservadas as correções de runtime, fonte relativo e ar stdout, que convertia LF em CRLF; os hashes finais vêm de arquivos extraídos. Publicadas 21 entradas textuais. Não houve nova compilação/corpus, promoção ou ganho de runtime. Licenças/notices/entrega, bootstrap/CI, variantes e gates integrais seguem abertos. A meta permanece ativa.

R02: [pacotes-fonte do SDK](FONTES_SDK_R02.md) recupera 59 archives de fontes para os 61 pacotes binários. As receitas coincidem com os hashes de `.BUILDINFO`; passaram 59 assinaturas, conferência de 431 entradas declaradas (380 checksums não SKIP e 51 SKIP explícitos), cinco exports Git offline sem gitlinks pendentes e 15 controles próprios. O erro inicial de hashes antes do fechamento de arquivos gerou 64 correções explícitas de recibo; payloads, assinaturas válidas e tentativas foram preservados, com regressão de buffer e HTTPS novo conferidas. Publicadas 87 entradas textuais e sidecars, sem corpos de terceiros. Não houve rebuild do SDK/provedor, novo corpus ou ganho de runtime medido. Revisão de receitas/geração, rebuild e entrega correspondente, notices/licenças, confiança externa, bootstrap/CI, QEMU/patches e gates integrais permanecem abertos. A meta segue ativa.

R02: [SDK reobtido sem cópias locais](SDK_REOBTIDO_R02.md) recupera os 61 archives e assinaturas nas versões exatas dos repositórios oficiais. O descriptor v2 retira os 16 conjuntos/5.942 arquivos de fallback e não conserva `local-runtime.tar`; as 61 assinaturas foram verificadas e os 17.970 arquivos permaneceram iguais. Uma semente com apenas os dois metadados publicados, junto aos downloads novos, produziu o mesmo descriptor. Passaram oito controles v1, cinco controles v2, configuração nova com seis headers/2.090 descritores/287 comandos, SDK imutável e DLL própria executável. Publicadas 45 entradas textuais. Não houve novo rebuild/corpus nativo, promoção da DLL ou ganho de runtime medido. Fontes/notices/licenças, confiança externa, bootstrap, publicação/CI, fechamento de acessos, variantes e gates integrais permanecem abertos. A meta permanece ativa.

R02: [SDK de configuração restaurado](SDK_CONFIGURACAO_R02.md) reproduz configure/Meson com Bash, UCRT64 e Python base em área nova. A seleção de 61 pacotes restaura 17.970 arquivos: 45 archives verificados e 16 conjuntos locais explícitos, cujos 5.942 arquivos ainda precisam de reobtenção independente. Foram preservados os 442 requisitos de compilação; passaram oito controles, seis headers, 2.090 descritores completos, 287 comandos de geração, fontes sem sobreposições, inventário imutável do SDK e DLL própria de prova. As referências de runtime inspecionadas não retêm os prefixos antigos. A tentativa inicial sem o diretório de auxiliares GCC foi recusada e preservada. Publicadas 35 entradas textuais. Não houve novo rebuild/corpus nativo, promoção da DLL ou ganho de runtime medido. Fechamento integral de acessos, archives ausentes, fontes/notices/licenças, confiança externa, bootstrap, publicação/CI, variantes e gates integrais seguem abertos. A meta permanece ativa.

R02: [assinaturas do SDK](SDK_ASSINATURAS_R02.md) acrescenta provisionamento que verifica os 19 archives com GnuPG antes de criar o SDK. As assinaturas passaram contra o keyring MSYS2 fornecido localmente; a restauração reproduziu os 442 arquivos e a DLL própria de prova voltou a compilar, ligar e executar. Passaram 13 controles, incluindo recusas reais de archive alterado com descriptor recalculado, assinatura trocada e chave ausente; o SDK não foi criado nesses casos. Publicadas 42 entradas textuais. Não houve novo rebuild/corpus do provedor ou ganho de runtime medido. A âncora externa, política de confiança/revogação, reobtenção/disponibilização, fontes/notices, SDK de configure, runtimes, CI e gates integrais continuam abertos. A meta permanece ativa.

R02: [SDK por pacotes MSYS2](SDK_PACOTES_R02.md) provisiona os 442 arquivos de compilação a partir de 19 archives fixados, sem ler a instalação UCRT64 na restauração. Todos têm proprietário único e identidade de pacote conferida; a extração em diretório com espaços reproduziu 135.452.909 bytes idênticos aos inputs do build anterior. Passaram 12 controles e uma DLL própria compilada/ligada/executada com GLib/pixman, headers slirp, recurso Windows e auxiliares do GCC. Três ensaios preservados expuseram os limites de headers/startup do subconjunto, que não é um SDK geral. Publicadas 35 entradas textuais. Não houve novo rebuild/corpus nativo ou ganho de runtime medido. Archives e assinaturas permanecem privados; assinaturas não foram revalidadas, fontes/notices/licenças, autenticidade/reobtenção, SDK de configure, runtimes e CI continuam abertos. A meta permanece ativa.

R02: [build com fontes reconstruídos](BUILD_FONTES_RECONSTRUIDOS_R02.md) integra o pacote de fontes à compilação real: uma semente com 150 arquivos de suporte/metadados exclui todos os 1.515 payloads nativos, que são repostos da restauração de 11.214 arquivos, sem transformar bytes ou alterar a receita v8. Passaram nove controles negativos, configuração nova sem sobreposições, 2.090 descritores, 287 comandos de geração, 1.427 grafos de decodificadores, 2.161 dependências, compilação limpa de 722 unidades e corpus de 147 processos. Foram 144 traces brutos iguais e três diferenças restritas ao contador diagnóstico de idle, com 16 testemunhas e oito controles do normalizador. Exports/imports/recurso foram preservados. Publicadas 31 entradas textuais. Não há promoção da DLL, ganho de runtime medido ou aprovação das variantes. Semente/fontes/SDK continuam privados; distribuição legal, notices, CI, sete plataformas e demais gates permanecem abertos. A meta permanece ativa.

R02: [fontes reconstruíveis](FONTES_RECONSTRUIVEIS_R02.md) restaura exatamente os 11.214 arquivos de configuração a partir de três bases Git fixadas e um patch de 233 caminhos, sem consultar a árvore de referência ou os repositórios originais durante a restauração. A configuração nova, offline e com dois jobs, conferiu 1.515 templates sem sobreposições, seis headers, 2.090 descritores de compilação e 287 descritores de geração. Passaram dez controles da ferramenta com fixtures próprias. Publicadas 22 entradas textuais, sem payloads/fontes/patches/SDK de terceiros ou telemetria do PC. Não houve novo rebuild/corpus, promoção de DLL ou ganho de runtime medido. O pacote de fontes permanece privado; distribuição legal, SDK, notices, CI, integração ao provedor de compilação, variantes e demais gates continuam abertos. A meta permanece ativa.

R02: [metadados gerados](METADADOS_GERADOS_R02.md) introduz receita v8 sem entradas congeladas de `out-module`, com 1.641 templates de outras categorias. Ninja e descritores de compilação são novos outputs da configuração; a assinatura dos 2.090 descritores e os 287 comandos de geração precisam coincidir com os oráculos vinculados. Os arquivos antigos não são renomeados como novos inputs. As duas referências a response files vazios foram retiradas, com expansão dos argumentos de link conferida. Passaram 39 controles (22 de configuração e 17 de metadados), rebuild de 722 unidades sem objetos antigos e corpus de 147 processos, mais 16 observações diagnósticas e oito controles do normalizador. Os 2.087 templates históricos, oito canônicos e quatro metadados retirados foram distinguidos. Comandos de compilação, 2.161 dependências, link semanticamente expandido, 203 exports/imports/recurso foram preservados. Publicadas 1.331 entradas textuais e registro de preparação. A contagem zero não fecha provisionamento/fontes/notices/CI, variantes ou os gates integrais, nem mede ganho de execução ou promove a DLL. A meta permanece ativa.

R02: [replay configurado](REPLAY_CONFIGURADO_R02.md) integra configure/Meson/Kconfig à receita v7, retirando os seis headers prontos da tabela e do pacote físico. São 638 saídas diretas, mais 43 intermediários de trace, com 1.645 templates e quatro entradas congeladas de metadados restantes. Fontes, perfil, runtimes e evidências são explícitos; os seis headers e os 2.090 descritores completos do Meson precisam coincidir antes da materialização. O pacote e o diretório final com espaços foram exercitados, usando área separada de configuração. Passaram 22 controles, verificação de leitura dos pacotes v4/v5/v6, rebuild de 722 unidades sem objetos antigos e corpus de 147 processos, com 16 observações diagnósticas e oito controles do normalizador. Grafo de comandos, 2.161 dependências, 203 exports/imports/recurso foram preservados; 2.091 templates históricos e oito canônicos foram distinguidos. Publicadas 1.323 entradas textuais. A configuração acrescenta custo de build e exige fontes/SDK explícitos; não há ganho de execução medido ou promoção do provedor atual. Metadados, provisionamento completo, fontes/notices/CI, variantes e gates integrais seguem abertos. A meta permanece ativa.

R02: [configuração por fontes](CONFIGURACAO_POR_FONTES_R02.md) reproduz os seis headers restantes com configure/Meson 1.5.0/Kconfig e geradores originais, offline, em diretórios novos. A semente de 11.214 arquivos precisou de uma sobreposição explícita do fonte de clock para conferir os 1.515 templates congelados; a reprodução final usou essa árvore e perfil explícitos, sem novas sobreposições nem leitura de origens para obter as opções. A seleção interna de DTC foi fixada conforme a referência. A política de includes de sistema do pkg-config eliminou uma diferença real em 2.077 comandos, preservando todas as flags no comparador; os 2.090 descritores completos do Meson coincidiram. Passaram 19 controles, incluindo ordem de includes e macros. Publicadas 40 entradas textuais e checagem adicional dos diretórios ausentes dos inputs declarados. A integração ao replay de 722 unidades, closure/provisionamento completo e rebuild/corpus permanecem pendentes; os arquivos congelados na receita continuam dez. Não há ganho de desempenho medido. A meta integral segue ativa.

R02: [replay dos decodificadores](REPLAY_DECODIFICADORES_R02.md) integra a ordem canônica ao executor auditado na receita v6. Retira os oito snapshots, totalizando 632 saídas regeneradas por 287 comandos e 184 entradas de geração. Restam dez entradas congeladas de out-module; a tabela contém 1.651 templates. A evidência fixa os hashes da política, entradas e cinco fontes/headers cobertos pelo check de efeitos. Passaram 18 controles, verificação dos pacotes históricos v4/v5, reconstrução relocada de 722 unidades sem objetos antigos e corpus congelado de 147 processos, com 16 observações diagnósticas e oito controles do normalizador. Os 2.091 templates históricos e oito hashes canônicos foram distinguidos explicitamente; grafo de comandos, 2.161 dependências, 203 exports/imports/recurso foram preservados. Publicadas 1.986 entradas textuais. Não há identidade binária entre as ordens, promoção do provedor atual ou ganho de desempenho medido. Provisionamento/fontes/notices/CI, configurações, variantes e os gates integrais da auditoria continuam abertos. A meta permanece ativa.

R02: [ordenação dos decodificadores](ORDEM_DETERMINISTICA_DECODERS_R02.md) identifica o desempate por conjuntos Python e verifica uma política estável em dois processos. Nos oito includes, somente 244 dos 1.427 blocos mudaram de ordem; as 1.194 atribuições conservaram expressões e bytes, com todo o restante do C igual. Passaram checks do subconjunto AST para 20 auxiliares, 380 campos `int` e 1.361 chamadas diretas de bitfield, 18 controles negativos e comparação com `graphlib` em 1.427 grafos reais/1.024 DAGs adicionais. Quatro unidades foram recompiladas nas duas ordens (oito objetos, dois jobs); todas diferem em código de máquina, logo não há identidade binária. A comparação COFF corrigiu `.bss` não inicializada sem ocultar diferenças de `.text`/`.pdata`/`.rdata`. Publicadas 36 entradas textuais, incluindo as versões dos instrumentos. A integração à receita e o aceite de DLL/corpus permanecem pendentes: nenhum snapshot foi retirado, o total congelado segue 18 e não há ganho de desempenho medido. A meta integral continua ativa.

R02: [geradores auxiliares](GERADORES_AUXILIARES_R02.md) ampliam o replay para receita v5: mais 20 saídas (17 keymaps, dois arquivos block e um GDB/XML), totalizando 624 saídas por 279 comandos e 175 entradas de geração. Os templates passam a 1.650, com 18 entradas congeladas restantes em out-module. Os oito decodificadores tentados foram recusados por divergência de ordem de linhas na ordenação topológica com conjuntos Python; seus snapshots permanecem, sem normalização de C ou aceite semântico presumido. Passaram 14 controles, reconstrução relocada das 722 unidades sem objetos antigos, reprodução dos 2.099 templates anteriores e corpus congelado de 147 processos, com 16 observações diagnósticas e oito controles do normalizador. Dependências (2.161), comandos, 203 exports/imports/recurso foram preservados. Publicadas 1.946 entradas textuais. A DLL candidata não foi promovida; não há ganho de desempenho medido. Decodificadores, configurações, provisionamento/fontes/notices/CI e os demais gates integrais permanecem abertos. A meta continua ativa.

R02: [geradores QAPI/trace](GERADORES_NATIVOS_R02.md) introduz receita v4 que substitui 604 templates por 163 entradas de schemas/geradores, com 259 comandos ordenados e 43 arquivos intermediários de trace também gerados. A execução Python isolada confere bytes contra a referência, audita aberturas e vincula 75 arquivos observados do runtime; o módulo próprio é executado dos bytes verificados, sem cache. Passaram 12 controles, incluindo saídas incorretas mesmo com hash do driver atualizado, escapes de leitura/escrita/subprocesso e imutabilidade do pacote. A reconstrução relocada compilou 722 unidades sem objetos antigos, com 2.161 dependências e grafo de comandos iguais, reproduzindo os 2.099 templates anteriores. Passaram 147 processos do corpus ARM/Core congelado, 16 observações diagnósticas e oito controles do normalizador; exports/imports/recurso foram preservados. A tentativa que consultava GCC no modo somente geração foi cancelada antes de objetos e a versão corrigida repetiu os gates. Publicadas 1.933 entradas textuais, sem corpos SDK/terceiros, binários ou logs privados do PC. Permanecem 38 entradas congeladas de out-module, provisionamento/fontes/notices/CI, demais variantes e todos os gates de hardware, lifecycle, precisão, desempenho e velocidades globais. A meta integral permanece ativa.

R04/R10: [elisão no serviço de um core](PUMP_SERVICO_R10.md) habilita o guarda por padrão sem ampliar grants, retirar conferências de relógio/geração ou alterar coortes com dois slots. Passaram 960 cenários/2.880 processos de ordenação, Stop, observadores e clock nos três modos, oito controles negativos e 210 regressões de coortes M4, Xtensa e dois cenários SAM3X ADC/IRQ. Fixtures antigos foram corrigidos para a recusa de driver duplicado no construtor e cancelamento após WFI com PC/contadores/tempo exatos; fontes e tentativas rejeitadas ficaram preservados. Em 56 janelas IRQ100k, a mediana das razões pareadas mostrou +8,73% GCC/+12,17% MSVC, com 11/14 e 13/14 pares mais rápidos. Os diagnósticos retiraram 100.000 eventos/passos por janela. A DLL não foi recompilada; o fixture corrigido foi religado contra as bibliotecas Core medidas, sem refazer as medições. Publicadas 4.274 entradas textuais, sem binários/SDK ou logs privados do PC. A vazão permanece perto de 0,28x e não resolve IRQ100k em tempo real, causa histórica, velocidades globais e demais gates. A meta integral permanece ativa.

R10: [IRQ100k exclusivo/serviço no Core](IRQ_CORE_BACKENDS_R10.md) compara o mesmo binário, firmware, descritor e DLL em 56 janelas alternadas GCC/MSVC, com 10.000 IRQs exatas em cada janela. Passaram quatro controles negativos, a interface anterior e comparação byte a byte da RAM de 128 KiB em duas fronteiras. O serviço perdeu aproximadamente 8,00%/9,98% pela mediana das razões de cada par; a vantagem do microbenchmark nativo não se transferiu ao circuito. O diagnóstico separado registrou 100.000 eventos/passos adicionais no serviço, orientando a investigação do retorno sem trabalho sem dispensar coordenação temporal. Os builds foram atualizados incrementalmente em cópias, sem recompilar a DLL; compilações terminaram antes das medições, com até dois jobs e testes sequenciais. Publicadas 863 entradas textuais, sem binários/SDK ou logs privados do PC. Nenhuma alteração de produção foi promovida; trace MMIO completo, IRQ100k em tempo real, causa histórica e demais gates da auditoria continuam abertos. A meta integral permanece ativa.

R10: [grants nativos e leitura da amostra 1,714x](CAMINHOS_GRANTS_NATIVOS_R10.md) executa 196 janelas de loop próprio sem MMIO/IRQ de guest e 28 janelas de consulta, com GCC/MSVC e a mesma DLL nos caminhos exclusivo/serviço. Grants 1–1.024 mantiveram instruções/ciclos/R0/PC exatos; quatro controles de contador incorreto foram rejeitados com cleanup/afinidade restaurados. O grant 1 observou 762–788 ns/instrução no exclusivo e 560–600 ns no serviço; consultas de ciclos observaram 18–28 ns/chamada. São custos do microbenchmark, sem integração ao circuito ou ganho de produto. A extração vinculada ao fonte/build original mostrou 6,705873 instruções por slice na execução 1,714x e confirmou que o campo `native` conta despacho de timers, não entradas TCG/API. A diferença de contratos/grants orienta o próximo comparador real, mas não prova a causa exata da amostra histórica nem autoriza ampliar grants contínuos. Não houve mudança de produção ou correção demonstrada de IRQ100k; a meta integral permanece ativa.

R01: [falhas no bootstrap de dois cores M4](FALHA_BOOTSTRAP_DUPLO_R01.md) distingue slots pedidos de CPUs criadas, retira o core falho sem liberar a reserva do peer e fecha cada instância pelo protocolo correspondente. O rollback com peers exige I/O/BQL, thread de construção, core atual e lista exata de peers M4 realizados sem execução. A primeira matriz encontrou recusa na CPU cujo handler terminou sem sucesso qdev no segundo slot; o diagnóstico mostrou a consulta ainda presa à fase de construção. A guarda de owner já existente passou a cobrir essa consulta, conservando as verificações de recursos. A rodada final aprovou 158 fechamentos: 50 de um core e 108 dos dois slots com dois cores, incluindo referências ao grafo falho/peer e chamador thread/fibra; oito observações confirmam a recusa anterior. A DLL de produto, sem hooks, recompilou duas unidades e reutilizou 720 objetos protegidos. Passaram 16 processos Core GCC/MSVC/792 sessões lógicas, fixtures e controles históricos do host; exports 203, imports 22 e recurso Windows coincidem. Históricos da falha/diagnóstico ficam preservados. A matriz finita M4 não aprova falhas arbitrárias/M3/Xtensa, restart/unload, roots globais, distribuição ou desempenho; a meta integral permanece ativa.

R01: [fechamento após falha nativa no serviço M4](FALHA_BOOTSTRAP_SERVICO_R01.md) conecta rollback inicial e retirada de CPU/AS/grafo ao serviço de um core `cortex-m4f`. O erro de start continua explícito; o serviço falho não vira ready. Passaram quatro observações da recusa anterior e 50 fechamentos em onze pontos de falha, relógios legacy/rational, chamador thread/fibra e seis referências externas que impedem o free até serem devolvidas. A guarda do modelo M4 foi acrescentada antes da consolidação e as campanhas foram repetidas. A DLL de produto não contém hooks: recompilou uma unidade, reutilizou 721 objetos protegidos e alterou somente `arm_service.inc` entre os 2.099 fontes. A rodada final Core GCC/MSVC passou em 16 processos nativos/792 sessões lógicas, mais os 34 fixtures e controles históricos do host; exports 203, imports 22 e recurso Windows coincidem. A referência do teste histórico agora é fixada por revisão, permitindo repetição após commit. Essa recuperação é terminal: falhas de dois cores/M3/outras ISAs, restart/unload, roots globais, rebuild independente, desempenho, distribuição e os demais gates permanecem abertos. A meta integral continua ativa.

R01: [recuperação da inicialização do host de serviço](RECUPERACAO_HOST_SERVICO_R01.md) corrige o bloqueio em `-EBUSY` depois de falha de carga, validação ou criação sem handle. A preparação pode ser repetida pelo mesmo owner, o módulo carregado é reaproveitado e as capacidades são publicadas após validação completa. Handle já criado continua retido nos retries de start. Passaram 34 processos de fixture GCC/MSVC, seis detecções dos defeitos no código anterior, duas verificações do retry já existente e 12 processos com o provedor ARM intacto, totalizando 780 sessões lógicas nativas. Os clientes reais foram recompilados; não houve reconstrução do aplicativo inteiro ou da DLL. As três falhas de preparação do ensaio foram preservadas e a rodada aceita repetiu ambas as matrizes. Rollback dentro do bootstrap nativo, restart/unload, demais plataformas, desempenho e distribuição continuam abertos; a meta integral permanece ativa.

R02: a [regeneração do perfil ARM](PERFIL_LINK_ARM_R02.md#regeneração-sem-cópia-manual-das-épocas) agora registra automaticamente as cópias e hashes dos scripts usados pela sonda. O preparador valida conjunto, caminhos e identidades das épocas e registra suas dependências Python. Uma nova execução sonda→preparação gerou receita e fontes/replay idênticos ao pacote de 722 unidades aceito. Passaram cinco controles negativos de metadados, antes de criar saída. Esta campanha reutiliza objetos somente no relink diagnóstico e liga a receita idêntica ao build limpo anterior; não representa nova compilação nativa ou novo corpus. Remove uma etapa manual oculta, mantendo abertos os geradores de configuração, fontes/notices, CI, lifecycle, plataformas e demais gates da meta integral.

R02: [perfil ARM derivado do mapa de link](PERFIL_LINK_ARM_R02.md) reduz a reconstrução congelada de 916 para 722 unidades, mantendo os 457 objetos explícitos e 265 membros selecionados dos arquivos estáticos. As 194 unidades omitidas já não entravam nessa DLL; os 2.099 arquivos de fontes e 442 requisitos de SDK continuam preservados. Um relink diagnóstico com objetos reutilizados preservou toda a imagem fora de três campos PE declarados, com controle negativo de membro realmente usado. Separadamente, a reconstrução limpa recompilou as 722 unidades, sem objetos antigos, e aprovou 147 processos funcionais: 20 clientes, 12 Scheduler, 48 Arduino SAM e 67 HAL F411. Foram 143 traces brutos idênticos e quatro comparações com o contador diagnóstico separado, sustentadas por 16 testemunhas e oito corrupções recusadas; 203 exports, 22 imports e recurso próprio coincidiram. Passaram 12 controles negativos/15 observações de integridade, e as 2.161 dependências são subconjunto das 2.462 anteriores. A redução demonstrada é de unidades compiladas (21,2%); não há ganho novo de runtime, memória ou tamanho atribuído a esse corte. Outros perfis, geradores/configuração, distribuição/fontes/notices/CI, desempenho e demais gates da auditoria permanecem abertos. A meta integral permanece ativa.

R02: [SDK relocado para reconstrução nativa](SDK_RELOCAVEL_R02.md) recompila 916 unidades sem objetos nativos antigos, com 2.462 dependências conferidas e 442 requisitos de SDK copiados (cerca de 129 MiB). O primeiro scan revelou o sysroot implícito do GCC MSYS2; a receita o torna explícito e trata o preprocessor windres em caminho com espaços por PATH restrito e vinculado. Passaram oito controles negativos/11 observações de identidade e os 147 processos aceitos de clientes, Scheduler, Arduino SAM e HAL F411. São 143 traces brutos idênticos e quatro comparações que registram separadamente o total de CHECKs do cliente de idle, variável também na referência; 16 execuções pareadas e oito corrupções de trace sustentam essa distinção. Exports 203, imports 22 e objeto de recurso próprio coincidem. Clientes Core não foram recompilados. Pacotes/fontes/SDK originais permaneceram preservados; os corpos nativos/SDK e binários ficam privados. Não fecha R02/CI/fontes/notices/licenças nem demonstra ganho de velocidade. A meta integral permanece ativa.

R07: [ADC nominal do Leonardo](AVR_ADC32U4_CORE_R07.md) acrescenta os doze canais ADC0/1/4..13, MUX5, referência interna ideal 2,56 V, DIDR0/2, single/free-running e a linha checked 28 (vetor 29). Passaram 84/84 testes Engine por compilador, 26 controles ADC32U4, 20 do Uno e 24 do provider checked. A falha nativa inicial expôs a diferença entre número de vetor e linha sem reset; a correção foi repetida nos controles e Engine, com a tentativa preservada. A campanha Core aprovou 1.592 cenários/3.148 épocas declaradas, incluindo a repetição dos 822 cenários imediatos anteriores e 768 processos nativos novos, sem reutilizar execuções da tentativa com IRQ errada. A imagem Arduino original do Leonardo agora chega à configuração USB, 0xd7, PC 2096/ciclo 1205, sem patches no SDK; setup permanece recusado. ADC diferencial/temperatura/high-speed/AREF/triggers externos e fidelidade física, USART1/USB, demais plataformas, desempenho/lifecycle e distribuição continuam abertos. A meta integral permanece ativa.

R07: [Timer4 síncrono e mapper I/O AVR](AVR_TIMER4_CORE_R07.md) acrescenta contador de dez bits, TC4H compartilhado, quinze divisores, PSR4 próprio, modos normal/fast/phase-frequency de contador/buffer, TLOCK e quatro IRQs do Leonardo. A agenda usa meios ciclos e estados interno/observado para a sincronização nominal 3+3. Passaram 83/83 testes Engine por compilador, 20 controles Timer4 e 24 checked; 324.000 casos de timeline e 1.024 de high por compilador. A primeira execução nativa revelou o limite de 16 janelas do provider. O espaço I/O agora usa permissões por byte para suas 224 posições, com sobreposição atômica e 442 acessos por suíte, oito suítes por compilador; não foi apenas aumentado o limite. A campanha Core aprovou 822 cenários/1.608 épocas. A retomada corrigiu a seleção de dois probes herdados pelo prefixo regression-, conferiu 820 resultados existentes e executou os dois faltantes, sem alterar o modelo. A imagem original do Leonardo agora chega a ADCSRA, PC 2044/ciclo 1179, sem patches; Uno conserva o desfecho anterior. PLL/COM físico/dead time/recursos avançados, ADC/USART/USB do Leonardo e os demais gates permanecem abertos. Não há certificação física ou ganho de throughput demonstrado; a meta integral continua ativa.

R07: [USART0, HardwareSerial e ISA unária](AVR_USART_CORE_R07.md) acrescenta fio PD0/PD1, modos assíncronos 5–9 bits/paridade/stops/U2X, três IRQs, buffers e voto de três amostras RX. O cliente HardwareSerial original revelou DEC ausente; NEG/INC/DEC/ASR/LSR/ROR foram implementadas juntas, com 12.582.912 casos por compilador. Passaram 82/82 testes Engine por compilador, 20 controles UART e 20 unários, além dos 20 controles checked anteriores. O probe da imagem preservada do Uno agora atravessa main/init originais e a API digital, com duas escritas e resultados 1/0 no ciclo 510. Leonardo continua em Timer4B. Passaram 596 cenários Core/1156 épocas, reunindo UART, HardwareSerial, startup digital original e a matriz imediata ADC anterior. Preservada a falha do contrato que deixava a linha baixa após TXDIS e gerava um terceiro quadro; o teste passou a conservar mark por pull-up, sem aumentar seu limite de wakes. Builds são incrementais privados, com 135/132 objetos preservados na repetição final e deltas identificados, sem aceite de reconstrução independente. Não há ganho de throughput demonstrado nem certificação física, de framework completo ou dos demais gates. A meta integral continua ativa.

R07: [ADC nominal do Uno e analogRead original](AVR_ADC_CORE_R07.md) acrescenta seis entradas PC0–PC5, referências nominais AVCC/interna, prescaler com bordas próprias, amostra e conclusão separadas, lock ADCL/ADCH, W1C/IRQ e free-running. Passaram 80/80 testes Engine por compilador, 20 controles semânticos e 424 cenários Core: 192 processos/384 épocas de circuito ADC, 56/112 de analogRead(A0…A3) do SDK original com entrada própria, 320 épocas de regressões selecionadas e contratos/probes. A primeira campanha usava primeira subida após um período inteiro; a revisão do divisor baixo corrigiu-a para meio período, e todos os 424 cenários foram repetidos. Preservados histórico dessa fase, aviso MSVC e correção do oráculo elétrico para incluir a carga GPIO de 10 Mohms sem relaxar a tolerância. Builds incrementais privados preservaram 130/128 objetos na repetição final, com deltas e objetos alterados identificados; não é rebuild independente. O startup original do Uno agora chega a UCSR0B (0xc1, ciclo 140); Leonardo continua em Timer4B. ADC do Leonardo, recursos analógicos avançados, UART/startups completos, fidelidade física e os demais gates permanecem abertos. Não há ganho de throughput demonstrado; a meta integral continua ativa.

R07: [Timer2 síncrono do Uno](AVR_TIMER2_CORE_R07.md) acrescenta contador/IRQ nos modos 0/1/2/3/7, sete divisores incluindo /32 e /128, buffers e PSRASY independente de PSRSYNC do Timer0/1, com GTCCR transacional. Passaram 79/79 testes Engine por compilador, 16 controles semânticos e 316 cenários Core: 168 Timer2/336 épocas, 272 épocas de regressões selecionadas, oito contratos e quatro probes. Os clientes foram construídos pelo CMake em cópias dos builds aceitos, com 17 etapas por compilador e 122/121 objetos preservados; não é rebuild independente. Timer1/3 foram repetidos nos subconjuntos declarados, e não nas matrizes anteriores inteiras. Preservados erro inicial de PATH/indentação e controle IRQ que revelou uma lacuna no oráculo, corrigida antes da campanha final. A imagem Arduino original do Uno agora alcança ADCSRA (0x7a, ciclo 120); Leonardo continua em Timer4B. ADC/startup completos, modo 5/clock assíncrono/OC físico do Timer2, demais hardware/periféricos/ISA, fidelidade, distribuição/CI/licenças, lifecycle global, IRQ100k e velocidades globais permanecem abertos. Não há ganho de throughput demonstrado; a meta integral continua ativa.

R07: [Timer3 e builds dos clientes AVR](AVR_TIMER3_CORE_R07.md) acrescenta uma instância 32U4 do mecanismo de 16 bits, com mapa/vetores nativos, TEMP independente e GTCCR transacional com Timer0/1. Passaram 78/78 testes Engine por compilador, 22 controles semânticos e 402 cenários Core: 168 Timer3/336 épocas, dois contratos novos, 228 regressões/448 épocas e quatro probes diagnósticos. Os grafos do Core começaram vazios; fases posteriores copiaram os builds desta campanha, com fontes e hashes conferidos. Preservadas as falhas de preflight SDK, namespace do contrato e expectativa de deadline sem supressão do compare inicial. Nenhum objeto dos builds aceitos anteriores foi inserido; as 402 execuções finais foram repetidas, pois os executáveis religados tinham hashes diferentes. A imagem Arduino original do Leonardo agora alcança Timer4B (0xc1, ciclo 1149); Uno continua em Timer2B. Timer2/Timer4, startup/placas completos, fidelidade, distribuição/CI/licenças, lifecycle global, IRQ100k, velocidades globais e demais gates permanecem abertos. Não houve medição de ganho de throughput. A meta integral continua ativa.

R07: [Timer1 de 16 bits no Core](AVR_TIMER1_CORE_R07.md) acrescenta modos internos 0–7, TEMP compartilhado, comparadores, flags/IRQ e GTCCR sincronizado com Timer0 para 328P/32U4. Passaram 78/78 testes Engine por compilador, 16 controles semânticos, 136 processos Timer1/272 épocas, quatro contratos e quatro controles com adaptador anterior recusado; 88 regressões anteriores passaram em 176 épocas. Adaptador, modelo e clientes recompilados, com 80 objetos comuns preservados por compilador e mapas verificando a exclusão do adaptador antigo; rebuild independente permanece aberto. A mesma imagem original Arduino agora alcança Timer2B no Uno e Timer3B no Leonardo, próximos gates desse startup. Preservadas as falhas de compilação do contrato, expectativa antiga de topologia e lookup de caminho Windows no coletor. PWM físico, captura por pad, demais periféricos/ISA, desempenho e os demais gates continuam abertos. A meta integral continua ativa.

R07: [construtores C++ e chamadas indiretas AVR](AVR_CONSTRUTORES_CPP_R07.md) acrescenta IJMP/ICALL e verifica cookie do construtor=109, duas chamadas por ponteiro e API digital original no circuito. Passaram 77/77 testes por compilador, 524.288 casos ISA por compilador, 12 controles semânticos, 112 circuitos/224 épocas e 60 regressões de relógio/120 épocas; oito ligações incorretas e quatro providers anteriores foram rejeitados. A validação recompila o cliente e reutiliza os 80 objetos publicados por compilador e o arquivo host, conservando os hashes; o cliente de relógio é copiado sem mudança. Não é rebuild independente. A mesma imagem original do Leonardo passou pelo IJMP antes ausente e alcançou TCCR1B (0x81), agora gate comum com o Uno. Preservada a falha inicial de lookup do símbolo C loop. SDK/startup completos, Timer1/periféricos, desempenho e todos os demais gates permanecem abertos; a meta integral continua ativa.

R07: [API digital Arduino original no Core](AVR_ARDUINO_DIGITAL_R07.md) acrescenta CPSE/SBRC/SBRS e executa pinMode/digitalRead/digitalWrite do SDK AVR 1.8.8 sem patches, com CRT e entrada própria. Os 25 fontes originais por modelo foram compilados em três composições; o startup original continua recusado em Timer1 no Uno e IJMP nos construtores do Leonardo. Passaram 76/76 testes Engine por compilador, 4.816.896 casos ISA por compilador, 12 controles semânticos, 112 circuitos/224 épocas nos fatores e troca em execução e 60 regressões do relógio C/120 épocas. Oito ligações incorretas e quatro providers anteriores foram rejeitados. A entrega amplia a biblioteca digital executável, sem aprovar framework, placas completas, USB ou ganho de desempenho. Os demais gates e a meta integral permanecem ativos.

R07: [endereçamento indireto AVR e C com pilha](AVR_ENDERECAMENTO_INDIRETO_R07.md) completa LD/ST X/Y/Z, pós-incremento/pré-decremento e LDD/STD Y/Z+q de 0 a 63, reutilizando aliases e callbacks com falhas atômicas. Builds novos GCC/MSVC passaram em 75/75 testes por compilador; o oráculo executou 3.551.616 casos por compilador e o programa C próprio com frame de 64 bytes passou em 38.912 execuções pelo loader ELF do Core, nas rotas estática/DLL e 19 partições. Quatorze defeitos privados foram compilados e rejeitados. Corrigido aviso de comparação no teste detectado por /WX, com repetição completa em cópias dos builds e histórico preservado. A entrega amplia a ISA finita; não aprova Arduino/placas completas, não repete todo o corpus elétrico e não demonstra ganho em IRQ100k. Os demais gates continuam abertos e a meta integral permanece ativa.

R10: [experimento privado de finalização do slice ARM](FINALIZACAO_SLICE_R10.md) reuniu limpeza icount e publicação do relógio sob o BQL já adquirido, sem mudar grants ou remover deadline/trabalho admitido. Recompilou três unidades e duas declarações internas em pasta privada, com 913 objetos nativos reutilizados e closures verificadas. Os 14 pares confirmaram 10.000 IRQs por janela e afinidade restaurada; as medianas candidata/referência ficaram em 0,283499x/0,284373x e 0,282506x/0,285131x. Somente 5/14 pares foram favoráveis, com dispersão preservada. Não houve ganho demonstrado; a candidata não foi promovida e não recebeu corpus completo/rebuild integral. Publicadas 816 entradas textuais sem binários/SDK/logs privados. A ordenação geral sob a região crítica não é certificada pelo fixture. IRQ100k, causalidade histórica e todos os demais gates permanecem abertos; a meta integral continua ativa.

R10: [IRQ100k por compilador e preparação nativa](IRQ_COMPILADORES_PREPARACAO_R10.md) mediu 14 pares/28 janelas no mesmo provider/ELF/descritor, com 10.000 IRQs exatas por janela e controles incorretos recusados pelos dois executáveis. GCC não melhorou essa carga: medianas completas 0,278081x versus 0,283992x MSVC; 3/14 pares favoráveis, sem descartar os demais. Compilações terminaram antes das medidas, profiling desligado, afinidade restaurada e plano de energia preservado. O perfil privado seguinte recompilou quatro das 916 unidades em duas variantes de stride, verificou closures e passou seis processos. Preparação icount ficou em 33–34 ms estimados, finalização em 20–21 ms e TCG em cerca de 150 ms, dentro de escopos inclusivos de toda a vida do owner; não são parcelas somáveis ou ganho de throughput. Publicadas 857 entradas textuais, sem SDK/binários/logs privados. Nenhum grant, fronteira ou provider de produção mudou. IRQ100k em tempo real, causalidade histórica, hardware/fidelidade/distribuição e demais gates continuam abertos. A meta integral permanece ativa.

R02/R03/R06/R07/R08: [firmware e circuitos no Core GCC/MSVC](CORPUS_WINDOWS_GCC_MSVC_R02.md) passaram em 262 processos, 131 por compilador: HAL STM32/F401 de referência, C/CRT/Timer0 nos dois AVR, UART/ADC Arduino SAM e dois núcleos LX6/LX7 de laboratório. A análise ampliada comparou 19.832 linhas semânticas, os dez fontes de oráculo e as duas matrizes entre si, incluindo leituras, IRQs, invalidações e conclusões de casos negativos. Providers, ELF e descritores foram conservados por hash; nenhum SDK/provider foi recompilado ou ajustado para o host. Corrigido `-municode` nos três clientes HAL genéricos. Preservados três preflights recusados de vínculo dos manifests e a rodada curta GCC; publicadas 1.158 entradas textuais, sem binários/SDK/logs privados. É validação cruzada do corpus existente, sem medição de throughput, novo periférico ou aceite das placas completas. Fonte/build/CI/licenças independentes, IRQ100k, fidelidade, lifecycle global e os demais gates permanecem abertos. A meta integral permanece ativa.

R02/R01: [portabilidade do Core Windows](CORE_WINDOWS_PORTABILIDADE_R02.md) corrige os bloqueios GCC de SEH e handles nativos. GCC e MSVC ligaram o executável oficial e passaram em seis testes por compilador, com contenção de falhas, exceção C++, isolamento por thread, Python/restart, fila do monitor e lifecycle de DLL/TLS. O teste de lifecycle mantém asserções em Release. Acrescentadas consulta correta do handle winpthreads para LQEMU/GHDL, leitura disponível de stderr com encerramento cooperativo, bibliotecas Windows explícitas e headers diretos ausentes. Debug/Release/LTO passaram; o LTO detectou descarte do filtro SEH e a correção foi revalidada na campanha completa. Dois clientes IPC dos executáveis oficiais verificaram circuito de 3,3 V, sete fatores configurados e 35.000 ns em passos explícitos, sem medir pacing automático. Preservadas fases não aceitas e reutilização de objetos identificada; 946 entradas textuais publicadas. Não há novo provider TCG, corpus completo no Core GCC, rebuild independente/CI/notices, ganho de IRQ100k ou encerramento dos demais gates. A meta integral permanece ativa.

R09: [armazenamento temporário do monitor SAM3X](SAM3X_MONITOR_ARMAZENAMENTO_R09.md) substitui o descarte após 8.192 bytes por uma fila com 32 KiB de payload fixo por direção e excedente em disco. Falhas de armazenamento precedem o commit UART; uma falha na drenagem restaura o lote inteiro. O cache do contador tornou-se atômico. Passaram 32 processos/54 épocas, incluindo 14 cenários do editor, browser, fluxos legados e traces UART/ADC idênticos; separadamente, GCC/MSVC verificaram 17 milhões de bytes cada, I/O curto, falhas, compactação e limpeza após término de subprocesso. Perfil SAM: 65.537 TX/16.385 RX sem descarte; propriedades Core: 25.000 bytes por direção e recuperação exata. Publicadas 2.471 entradas textuais, com fases não aceitas preservadas. Sem medição de ganho: I/O síncrono tem custo ainda não quantificado. A fila não garante ACK/entrega visual nem recuperação após energia; legado, FPGA/CLP/gráficos/áudio, IRQ100k, sete plataformas, fidelidade, lifecycle, distribuição/licenças e demais gates continuam abertos. A meta integral permanece ativa.

R08/R09: [monitor UART pelo editor](SAM3X_UART_MONITOR_EDITOR_R08.md) publica capacidades frias por descritor/instância, sem persistir hints ou caminhos de DLL no projeto, e captura somente quadros concluídos em buffers independentes do RHR/IRQ. O menu UART0 e os painéis funcionam no checked; envio não implementado é desabilitado na interface e recusado também no Core. Encontrada perda real no dreno paralelo TX/RX: um lado já consumido desaparecia se o outro retornasse busy. Controle determinístico reproduziu o defeito; a leitura agora publica cada sucesso separadamente, serializa polls e ignora respostas de inscrições fechadas. Contadores de overflow tornam perdas do buffer de monitor visíveis, mas não encerram o requisito global sem perdas. Passaram 33 processos/54 épocas: perfil, quatro unitários, 14 cenários do editor/28 épocas nos fatores/troca e idle off/on, browser com mensagens reais por replay, três fluxos anteriores SAM/AVR e dez replays nativos/20 épocas com traces/estados iguais. Passaram separadamente seis processos C GCC/MSVC e o monitor ESP32 anterior com adaptador real/arena sintética, sem alegar firmware CPU ESP32. Preservadas fases recusadas e erro do coletor ao encontrar DLL em input dentro do repositório; normalização CRLF→LF ligada ao snapshot anterior e a 449 arquivos JavaScript emitidos idênticos. O pacote final é somente textual, com 1.342 entradas. Recepção enviada pelo monitor, tráfego sustentado/backpressure, IRQ100k, corpus/placas completos, lifecycle, distribuição/licenças, sete plataformas e velocidades globais permanecem abertos. A meta integral segue ativa.

R08: [UART SAM3X e Serial original do Arduino](SAM3X_UART_ARDUINO_R08.md) acrescenta perfil explícito com gate PMC ID8, PA8/PA9 em mux A e IRQ8. Modelo C próprio, cinco paridades, buffers THR/shift, RHR/erros, gate e fase racional; PDC ativo e eco/teste recusam. Passaram os vetores GCC/MSVC, quatro testes CMake portáteis e 100 processos Core/196 épocas: 48 cenários UART/96 épocas, dois controles sem fio/quatro épocas, 48 regressões ADC/96 épocas com traces e estados anteriores iguais e dois perfis. Sketch ligado com 56 fontes originais do SDK, USB e UART_Handler preservados; 80 bytes e 864 amostras elétricas por época positiva, nos fatores 1/1,5/2/2,5/3/Livre, duas origens, exclusive/service e idle off/on. Mantido o provedor ARM da reconstrução anterior; ponte altera PMC/adaptador e acrescenta UART. 79 objetos comuns são idênticos e o único regenerado coincide após normalização privada de metadados, com fonte igual; nenhuma cópia normalizada foi ligada. Registrados erro de indentação, consulta RX_BUSY ausente e correção do oráculo elétrico para o pull-up real do circuito nominal. Publicadas 997 entradas textuais, sem SDK/binários/logs privados do PC. Frontend serial, PDC/USARTs e periféricos restantes, corpus/placa/fidelidade completos, desempenho/IRQ100k, lifecycle, distribuição/licenças, sete plataformas e fatores globais continuam abertos. A meta integral permanece ativa.

Circuito R07: [GPIO AVR em McuComponent/Session](AVR_GPIO_CORE_R07.md) acrescenta perfil lógico de laboratório com fonte 5 V, feedback de pad, entradas aceitas e proteção de descritor. Core MSVC novo: 60 inicializações nos modelos/fatores/origens, Stop/Start e DLLs MSVC/GCC, mais 12 referências F411; dois controles semânticos rejeitados. Build completo GCC/Windows falhou em CrashGuard/PythonRuntime preexistentes, com evidência preservada. UI, placas/mux/fuses, periféricos e aceite Arduino continuam pendentes.

Scheduler R07: [conclusão planejada AVR no Core](AVR_SCHEDULER_R07.md) liga Session/Scheduler reais a instruções multiciclo e preserva IRQ admitida, amostragem no instante aceito e cancelamento sem I/O. GCC/MSVC: 63/63 testes opt-in, 112 cenários Core/RC nos fatores e troca em execução, 42 regressões do host ARM, quatorze controles negativos da ponte e regressão ISA 55/55/dezesseis controles. McuComponent, GPIO elétrico de placa, periféricos e comparação de backend continuam pendentes; não é aceite Uno/Leonardo.

CPU/API R07: [provider AVR checked opt-in](AVR_CHECKED_R07.md) liga o carregador ELF do Core ao intérprete pelas rotas estática e DLL. GCC/MSVC: 59/59 testes com a opção ligada, 55/55 no padrão, 38.912 execuções CRT, 152 GPIO e dez controles negativos. Sessões em duas threads, owner/reentrada, saída concorrente e ausência do módulo após FreeLibrary foram verificados. Não atravessa ainda CheckedCpuSession/McuComponent/Scheduler elétrico; comparação de backend e aceite Uno/Leonardo continuam abertos.

Loader R07: [preparação AVR no Core](EXPERIMENTO_AVR_R07.md) carrega ELF/BIN nos dois perfis com Flash/SRAM Harvard distintas, validação finita e armazenamento sem barramento. Por compilador GCC/MSVC: 4 imagens AVR válidas/38 recusas, 8 ARM válidas/33 recusas e 55/55 testes portáteis. Não registra runtime AVR checked nem fecha Uno/Leonardo; ponte CPU/API, causalidade elétrica, periféricos e comparação independente continuam pendentes.

GPIO R07: [I/O e portas AVR](EXPERIMENTO_AVR_R07.md) acrescenta callbacks com ciclo/retorno imediato e modelo digital PIN/DDR/PORT dos dois perfis. Passaram 392 casos válidos de pino e 76 execuções C/CRT com trace de writes/ciclos, além das regressões; builds portáteis 55/55 GCC/MSVC e dezesseis controles negativos. Sem integração elétrica/Core, mux/fuses, PUD/sincronizador ou controle de IRQ de GPIO.

CRT R07: [startup AVR](EXPERIMENTO_AVR_R07.md) executa fonte C própria ligada ao CRT real, com cópia `.data`, limpeza `.bss` e entrada em `main`. Passaram 19.456 execuções com CRT e outras 19.456 de regressão sem CRT; builds portáteis 54/54 GCC/MSVC e doze controles negativos. Arduino/periféricos, loader de produto, comparação externa/TCG e integração continuam pendentes.

C compilado R07: [smoke AVR](EXPERIMENTO_AVR_R07.md) executa fonte própria compilada por avr-gcc para os dois perfis, sem CRT/periféricos. Passaram 19.456 execuções variando entrada/orçamento e 8.388.608 casos SUBI por compilador; builds portáteis 53/53 GCC/MSVC, dez controles negativos. Arduino/boot, loader geral, comparação externa/TCG e integração permanecem pendentes.

Perfis R07: [formas CPU 328P/32U4](EXPERIMENTO_AVR_R07.md) fixam memória e vetores distintos, slots reservados e inicialização/reset de CPU com SRAM preservada. Passaram 32.768 origens e 67 pedidos de vetor por compilador; builds portáteis 52/52 GCC/MSVC. Não são placas registradas; clocks/periféricos/boot, demais variantes, TCG e firmware real seguem pendentes.

IRQ R07: [admissão AVR](EXPERIMENTO_AVR_R07.md) acrescenta BSET/BCLR e RETI com tabela/latch serializados, entrada de quatro ciclos sem instrução aposentada e atraso após SEI/RETI. Passaram 4.096 pares de prioridade e 2.048 pares SREG por compilador; testes portáteis 51/51 GCC/MSVC e oito controles negativos. Não é controlador de chip; reset, regras adicionais, TCG, firmware e integração permanecem pendentes.

Pilha R07: [SP/chamadas AVR](EXPERIMENTO_AVR_R07.md) acrescenta PUSH/POP/RCALL/RET e IN/OUT de SP/SREG. Por compilador: 524.288 casos SP, 2.048 pares I/O e chamada aninhada com sete instruções/19 ciclos. Passaram 50/50 testes portáteis GCC/MSVC e seis controles negativos. IRQ/latências/reset, chips/periféricos, TCG e firmware real continuam pendentes.

Memória R07: [fatia Harvard/dados AVR](EXPERIMENTO_AVR_R07.md) acrescenta LDS/STS e LPM, SRAM emprestada e aliases de registrador/SREG. Por compilador: 262.144 acessos de dados e 98.304 leituras de Flash; builds portáteis 49/49 GCC/MSVC, quatro controles negativos. I/O ausente é recusado; stack/IRQ/chips, TCG, firmware e integração continuam pendentes.

Ampliação R07: [branches e blocos AVR](EXPERIMENTO_AVR_R07.md) acrescenta BRBS/BRBC e execução por orçamento. Por compilador: 1.572.864 branches, 4.096 pares de registradores e 19 partições de orçamento, além da matriz ALU anterior. Passaram 48/48 testes portáteis GCC/MSVC e dois controles negativos. Segue um experimento isolado; dados/IRQ/chips, comparação TCG e firmware real permanecem pendentes.

Início R07: [experimento AVR](EXPERIMENTO_AVR_R07.md) implementa sete instruções isoladas e testa 2.097.152 combinações aritméticas por compilador, mais recusas e controle negativo. Engine portátil: 47/47 GCC e MSVC. Não registra backend ou chip; Harvard/dados/IRQ, comparação com TCG, integração e firmware Uno/Leonardo continuam pendentes.

Campanha mista R09: [MCU/FPGA/CLP e retenção](VELOCIDADE_GLOBAL_R09.md) passou em 14 combinações legado/racional, com 112 amostras idênticas e 28 limites de consumidor respeitados. Usa a rota MCU legada em processo novo; não fecha o mesmo corpus no serviço checked. A inspeção confirmou que o componente Audio Out não fornece ainda o fluxo de amostras necessário; áudio permanece implementação pendente.

Campanha posterior R09: [CLP/FPGA](VELOCIDADE_GLOBAL_R09.md) passou com GHDL real: sete traces CLP, sete FPGA e sete FPGA ligado ao CLP (fatores e troca em execução), com 56/112 amostras verificadas. Objetos comuns do Core e VPI existentes foram identificados e reutilizados explicitamente. Áudio, corpus misto ampliado, bancada e capacidade sustentada continuam pendentes.

Atualização R09: [velocidade global](VELOCIDADE_GLOBAL_R09.md) corrige a espera fixa antiga interferindo nos fatores selecionados. Compilação da extensão, controlador e gráficos com IPC/Core real passaram nos seis fatores, incluindo retenção, pausa e reinício. Aceite FPGA/CLP/áudio e throughput sustentado seguem abertos.

Atualização R01/R04: [clock no serviço](CLOCK_SERVICO_R01.md) integra um core racional com HAL F411 a 100 MHz e Stop/Start. Passaram reconstrução de 916 unidades, 20 clientes de baseline, 20 casos dedicados de clock, Core novo, 39 execuções HAL nos fatores/origens e 67 regressões exclusivas. Clock multicore, demais corpus/produtores, precisão, outros chips e distribuição permanecem pendentes; esta atualização não encerra o roteiro completo.

Objetivo vigente do usuário: entregar o proposto em `AUDITORIA_ARQUITETURAL_LQEMU.md`. A solicitação autoriza avançar no roteiro; não transforma o piloto F411 na conclusão do escopo. Permanecem os alvos F411, LX6, LX7, ATmega328P, ATmega32U4, SAM3X8E e variantes AVR delimitadas, além dos requisitos globais de velocidade/observação. O objetivo inteiro continua aberto.

## R00 — revisão recebida

O agente independente produziu [REVISAO_INDEPENDENTE_R00.md](REVISAO_INDEPENDENTE_R00.md), a partir de inspeção própria, sem alterar o produto. Confirmou A01–A08, limitou a recomendação C a experimento e rejeitou tomar as estimativas de calendário como prazo demonstrado. Identificou também `core_runtime_used` além de `runtime_claimed`; zerar somente um claim não resolveria sessões.

Direção de execução: conduzir experimentos pequenos sob C e preservar TCG/referência. Não executar exclusões nem uma reescrita universal de QOM antes de comparar o custo e comportamento das alternativas de R01. O novo objetivo do usuário autoriza essa continuidade; decisões de arquitetura de produção permanecem condicionadas às provas do roteiro. A revisão entregue não fecha sozinha toda R00: definição finita das variantes/capacidades e decisão definitiva de ciclo de vida ainda precisam ser consolidadas.

## R02 — entrada Windows corrigida, etapa parcial

Mudança: `engine/CMakeLists.txt` configura `-municode` somente no alvo `cpu_checked_dll_client`, quando `MINGW` é verdadeiro. Conserva `wmain` e os caminhos Windows wide, sem alterar o provedor, ABI ou fontes do cliente. O caminho MSVC não recebe essa opção.

Validação em diretórios novos externos ao repositório:

| Gate | GCC/MinGW | MSVC |
|---|---|---|
| configure + build agregado Release | passou | passou |
| CTest portátil | 46/46 | 46/46 |
| cliente carregando a DLL ARM real | passou | passou |
| mesmo cliente com descritor em caminho com espaços/acentos | passou | passou |

O cliente real verificou `guest=39 mmio=2 systick=1 idle=bounded snapshot=1 handleCleared=1`, ABI `32/40/176`. O provedor é o artefato experimental existente de SHA256 `f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`; não foi recompilado ou promovido. A comparação entre compiladores valida essa fronteira, não equivalência de todos os chips ou unload.

Comandos, logs e hashes: [execucao/r02-windows/manifesto.json](execucao/r02-windows/manifesto.json). A falha inicial da auditoria é preservada como baseline; os documentos anteriores continuam históricos. A01 está resolvido na configuração Windows ensaiada. R02 permanece aberto para reconstrução do provedor sem q9, fontes/geradores/toolchain empacotados, objeto de recurso e notices de distribuição.

## Estado do roteiro completo

| Item | Estado e próxima evidência |
|---|---|
| R00 | parecer independente entregue; consolidar escopo finito e decisões restantes |
| R01 | parcial: serviço/Core, épocas, idle racional/SysTick/IRQ, carga por grupo e Stop/Start com owner residente no circuito/IPC; interface, clock/reset em operação e falhas/corpus completo ainda pendentes |
| R02 | parcial: entrada/link validados; 916 unidades nativas reconstruídas de fontes e repetidas com pacote relocado; 108 casos Core e 12 observações nativas; regeneração/provisionamento/distribuição/licenças pendentes |
| R03 | parcial: perfil CE/UFQFPN48, assembly e HAL F411 a 100 MHz, GPIO/EXTI/SysTick/TIM2/USART2/DMA1 e guards no circuito; ampliar corpus, placa e aceite físico pendentes |
| R04 | parcial: coortes/MMIO, idle racional/por deadline, SysTick/IRQ, entradas aceitas, cancelamento e idle coordenado no corpus de dois M4; clocks independentes no serviço, demais produtores, precisão e equivalência ampliada de filas pendentes |
| R05 | parcial: recorte DMA1/USART2 direto/FIFO e cenários de desconexão/canal/stop exercitados; demais modos/IPs, Flash, watchdog/baixo consumo e erros por recurso pendentes |
| R06 | parcial: serviço checked/Core LX6/LX7 de dois núcleos intercalados, ELF/debug/WAITI/CCOMPARE, RAM/TB coerentes, épocas/retirada, matriz/IRQ por software e [GPIO/IOMUX elétrico](ESP32_GPIO_CORE_R06.md); placa/UI completa, demais IPs/memória de SoC/boot/ESP-IDF, rollback/restart/unload, soak e desempenho pendentes |
| R07 | parcial: ISA/loader/provider, Session/Scheduler, GPIO 5 V, SDK/IPC, persistência, inserção visual e menu/Run no circuito raiz para 328P/32U4; assistente/carregador ensaiados com Core oficial MSVC e renderer real; faltam subcircuitos/Dashboard, instalação, placas/mux/fuses, comparação TCG, ISA/periféricos/corpus Arduino; Core GCC/Windows falhou em código preexistente |
| R08 | parcial: [CPU/armazenamento](SAM3X_CORE_R08.md), [PMC/PIO](SAM3X_PIO_CLOCK_R08.md) e [startup SAM/CMSIS publicado](SAM3X_SDK_STARTUP_R08.md); RAM, clock nominal 84 MHz, SysTick/IRQ elétrica; Arduino main/init/sketches, ROM/boot completo, espelhos SRAM, demais IPs, fidelidade física e placa/UI pendentes |
| R09 | parcial: captura/arquivo/monitor de áudio e corpus FPGA/CLP com um/dois F411 nos fatores, Livre e troca; áudio misto, interface completa, soak, backpressure ampliado e taxas sustentadas pendentes |
| R10 | parcial: 1.000 Stop/Start por clock/fator (12.000 execuções), memória e shutdown no recorte ARM; corpus integral, outros chips, rebuild/distribuição e soak ativo pendentes |
| R11 | posterior: detalhamento por demanda com oráculo |

Próxima ação: contrato e experimento de R01. Não usar o sucesso dos clientes atuais — cada um num processo novo — como prova de duas sessões no mesmo runtime. Não reutilizar os registries terminais reinicializando flags isoladas. Se uma alternativa recusar múltiplas instâncias, isso deve ser medido e descrito como limitação, e não como atendimento ao escopo.

Atualização R01: [CONTRATO_SESSOES_R01.md](CONTRATO_SESSOES_R01.md) especifica a fronteira desejada e o que foi observado, sem alterar o provedor. Próxima ação executável: mapear propriedade do menor contexto nativo e preparar comparação de transporte por horizonte; as sondas de processos não substituem integração ao Core nem fecham o objetivo.

Atualização R02 de 22/12: [RECONSTRUCAO_NATIVA_R02.md](RECONSTRUCAO_NATIVA_R02.md) registra a reconstrução completa da baseline nativa aceita, seguida de compilação a partir de fontes relocadas, sem reutilizar objetos nativos antigos. Isso supera a limitação técnica de depender dos objetos de q9 no ensaio; ainda não entrega uma distribuição pública reconstruível em checkout limpo. A08 ganhou origem técnica comprovada do recurso Windows, sem aprovação jurídica. As afirmações anteriores desta seção sobre “não recompilado” descrevem a rodada inicial e não esta nova evidência.

Próximo passo R01 delimitado no [mapa de propriedade](MAPA_CONTEXTOS_R01.md): separar o serviço global de contextos por CPU, testar dois estados/memórias independentes no mesmo serviço e só depois expandir timers/IRQ/reinício. Nenhuma flag singleton foi zerada para simular atendimento.

Atualização R01 de 22/12: o [experimento de dois contextos](EXPERIMENTO_DOIS_CONTEXTOS_R01.md) executou nove instruções nativas verificadas no mesmo serviço, com estados/backings/callbacks distintos. Três controles negativos passaram; a reconstrução final recompilou 916 unidades, e 12 observações GCC/MSVC confirmaram que a API checked normal continua exclusiva. O close individual retornou `-ENOTSUP` e reteve o contexto; o peer ainda executou. Próxima ação: resolver a propriedade de encerramento por contexto/grupo e a reutilização do serviço, sem promover o fixture privado nem tomar `_exit` como teardown.

Atualização posterior R01: [ENCERRAMENTO_GRUPO_R01.md](ENCERRAMENTO_GRUPO_R01.md) registra owner-close/retirada de mapas e AS do contexto 0, confirmações RCU e buffers inacessíveis, com peer ainda executando; após a saída permanente do owner, os dois objetos e recursos TCG/RCU foram liberados. A reconstrução final recompilou 916 unidades e passou em 22 workers positivos (11 com pin externo) e cinco controles negativos, além das 12 observações da API normal. O experimento corrigiu a posse dos metadados RR compartilhados, incluindo CPUs removidas da lista nativa mas ainda vivas. Não implementou sessões sequenciais no mesmo serviço nem promoveu a capacidade à produção. Próxima ação: fronteira serviço/sessão reutilizável, com os gates restantes de falha, concorrência e tempo. O documento também corrige a interpretação do número literal `-95` no log antigo; a recusa demonstrada era simbólica `ENOTSUP`.

Nova implementação R01: [SESSOES_REUTILIZAVEIS_R01.md](SESSOES_REUTILIZAVEIS_R01.md) descreve `arm_session.h` e a fronteira implementada em `arm_instance.c`: CPU/serviço persistem, bindings/handles têm admissão e drenagem próprias. O fixture recompila o componente real e verifica 64 rebindings por caso positivo, sem reiniciar o serviço, com peer, buffers antigos inacessíveis e handles tardios recusados. Há provas de pin externo, pedido concorrente admitido e preflight de hold recuperável. O harness também passou a respeitar a fronteira temporal do produtor, reescalonando trabalho do peer em vez de repetir chamadas com orçamento zero. A API checked normal continua exclusiva; a próxima ação é integrar o serviço/sessão ao backend/host com capacidades e horizonte de tempo explícitos, antes de alegar multi-MCU do produto. R01 e o objetivo inteiro continuam abertos.

Avanço posterior R01: [SERVICO_PUBLICO_CORE_R01.md](SERVICO_PUBLICO_CORE_R01.md) registra a capacidade pública opcional e `CheckedCpuService`/`CheckedCpuSession` reais, com bootstrap e domínio de propriedade no produto. Reconstrução de 916 unidades, 390 sessões lógicas em seis execuções do Core, clientes C GCC/MSVC para um e dois cores, legado nativo 12, Core legado 108 e CTest portátil 46/46 por compilador passaram. Próxima ação: integração temporal ao Scheduler e gates de falha/soak, preservando o caminho legado. O serviço é terminal após seu shutdown; recuperação de realização nativa parcial ainda não está aprovada. Não houve suporte novo a chips nem medição nova da regressão IRQ.

Origem temporal R01/R04: [TEMPO_SERVICO_R01.md](TEMPO_SERVICO_R01.md) implementa uma extensão opcional de leitura própria/global, fase, ciclos e geração do binding. As 916 unidades foram reconstruídas; 780 sessões lógicas, 1.548 leituras racionais, ABI GCC/MSVC e um oráculo fracionário a 12 MHz passaram. Três corrupções controladas foram detectadas em 18 casos do Core; o novo host também conserva o uso do provedor anterior sem a extensão. Há observabilidade para ancorar a próxima integração ao Scheduler, sem aprovação de despacho temporal, timers/idle/clock ou causalidade do circuito. O objetivo integral permanece ativo.

Coortes R01/R04: [SCHEDULER_SERVICO_R01.md](SCHEDULER_SERVICO_R01.md) liga o serviço ao `CheckedCpuScheduler` existente, com época comum e grants settled. Passaram 340 casos GCC/MSVC: 120 de dois MCUs (720 sessões), 216 legados e quatro recusas de capacidade. O oráculo preserva diferenças de avanço entre cores após cancelar um deles; compara dados/timestamps/ordem por fator e perfil. O provedor nativo foi reutilizado com hash verificado. Próxima ação: integrar a seleção pelo circuito e o conjunto de produtores/idle/timers/IRQ/clock, antes de promover suporte do produto. Não há medição nova de throughput ou conclusão de R01/R04.

Idle R01/R04: [IDLE_SERVICO_R01.md](IDLE_SERVICO_R01.md) implementa idle racional/SysTick/IRQ no serviço, reinserção explícita antes do grant e época baseada no maior instante concluído, com drenagem de trabalho TLB/AS. Corrige o CPU dormente segurando a timeline depois de cancelar uma sessão. A reconstrução de 916 unidades, 144 casos de idle (864 sessões), 316 de regressão do Core, ABI de um core e 12 observações legadas passaram. As 41.832 leituras temporais respeitaram monotonicidade/horizonte; 12 controles negativos foram detectados. R01/R04 seguem abertos para circuito, demais produtores, clock/DMA, falhas e soak. A precisão ns dos timers nativos e a falta de benchmark/aceite físico estão documentadas; o objetivo integral permanece ativo.

Circuito R01/R04: [CIRCUITO_SERVICO_R01.md](CIRCUITO_SERVICO_R01.md) integra grupos à Session/McuComponent e ao IPC. A matriz cobre duas MCUs ligadas eletricamente, três recargas, falha de mapeamento do segundo membro, retirada no owner e regressão da carga exclusiva. O serviço exige clock racional e plano fixo; interface, reinício terminal, clock/reset em operação, outros produtores e soak seguem pendentes. Não há novo aceite de hardware ou benchmark de IRQ/fatores sustentados. O objetivo integral continua aberto.

F411 R03: [FATIA_F411_R03.md](FATIA_F411_R03.md) inicia o alvo prioritário com descritor CE próprio, 128 KiB SRAM sem CCM, pacote finito e firmware RCC/PA0/EXTI0/PC13. Passaram 24 casos nos seis fatores, firmware RCC F405 e três testes do IP; o RCC fixo foi parametrizado para remover a obrigação herdada de CCM apenas quando o perfil assim declara. Não se aprova a placa completa, HAL/PLL, outros periféricos ou fidelidade física por essa fatia. R00–R10 continuam no objetivo integral.

HAL F411 R03: [HAL_F411_R03.md](HAL_F411_R03.md) acrescenta perfil RCC explícito e FLASH/PWR Scale 1, firmware com HAL/CMSIS reais a 100 MHz, SysTick/HAL_Delay e PC13 elétrico. Os 12 traces normais coincidem por fator/origem; passaram quatro recusas, stop, modo sem capacidade, HAL F401 e três suítes de IP. Seis corrupções do oráculo foram detectadas. A mudança de clock no serviço compartilhado continua recusada antes de bootstrap; timers/UART/DMA e outros recursos F411, bancada e o objetivo integral seguem abertos. Não há novo benchmark de IRQ ou vazão sustentada.

IO/DMA F411 R03/R05: [IO_DMA_F411_R03.md](IO_DMA_F411_R03.md) reúne TIM2, USART2 em circuito, DMA1 direto/FIFO e aplicações HAL próprias. Passaram 48 execuções Core, incluindo 36 positivas nos fatores/origens, cinco comportamentos, duas recusas e cinco regressões F401. Os traces completos coincidem por variante e dez corrupções foram detectadas. O oráculo distingue deadline do periférico e admissão na borda de CPU, sem alterar o produto ou deslocar o deadline. Lifecycle da aplicação, clock no serviço, demais capacidades, bancada e o objetivo integral seguem abertos.

Stop/Start R01/R10: [OWNER_RESIDENTE_R01.md](OWNER_RESIDENTE_R01.md) mantém a thread dona do serviço durante a parada lógica. Passaram 1.000 reinícios por combinação nos seis fatores a 16/12 MHz: 12.000 execuções, 24.000 bindings, identidade nova e origem local zero; shutdown fecha o serviço e faz join. O crescimento máximo de memória privada após aquecimento foi 660 KiB. Também passaram dez suítes selecionadas do Core, testes focados GCC/MSVC e controles de Stop/destrutor com bindings ativos. Isso não equivale ao soak com firmware ativo de todos os alvos. O custo de manter cache/serviço e as pendências de falhas nativas, outros chips, velocidades globais e distribuição continuam explícitos.

Desempenho R10: a [baseline checked/Core de IRQ](BASELINE_IRQ_CHECKED_R10.md) confirma atendimentos exatos e mede sete repetições por frequência. A mediana atual a 100 kHz foi 0,02461x; diagnóstico separado encontrou 3,23 milhões de eventos por 100 ms virtuais, com idle por ciclo. O próximo alvo é uma consulta opcional de deadline nativo e salto de idle com despertar externo, preservando causalidade. O resultado não resolve nem compara causalmente a regressão histórica de outro backend.

Idle planejado R04/R10: [IDLE_PLANEJADO_R04.md](IDLE_PLANEJADO_R04.md) implementa a consulta opcional e o salto exclusivo. Nos sete pares no mesmo binário, IRQ 100 kHz passou de 0,03610x para 0,25908x (7,18 vezes), ainda abaixo de tempo real; 10 kHz chegou a 2,57816x e 1 kHz a 22,57133x no recorte WFI. Passaram reconstrução de 916 unidades, 67 regressões HAL, entradas com rejeição adaptativa e controle negativo, 52 casos SysTick e 144 do serviço anterior. Clock dinâmico/idle planejado no serviço, caminhos acordados, outros alvos, precisão, distribuição e velocidades globais permanecem abertos.

AVR R07: [criacao pelo SDK/IPC](AVR_IPC_R07.md) registra o perfil explicito mcu.checked no CoreApplication e no cliente da extensao. Passaram 32 inicializacoes IPC, 60 pelo circuito e 12 casos F411; compilacao da extensao e 16 testes CoreClient passaram. O build incremental reutilizou 80 objetos comuns com hashes inalterados. Persistencia/paleta/UI, placas/perifericos, desempenho sustentado e o objetivo integral continuam abertos.

AVR R07: [perfil no projeto](AVR_PROJETO_R07.md) conserva descritor/pinos, relativiza caminhos e liga os conversores reais do editor ao payload checked. Passaram compilacao host/Webview, serializer/fixtures, ensaio do editor contra IPC mock, 16 testes CoreClient e 18 do modelo esquematico. Paleta, firmware pelo editor, subcircuitos/Dashboard e os demais gates da auditoria permanecem abertos.

AVR R07: [firmware no editor](AVR_FIRMWARE_EDITOR_R07.md) acrescenta provider local explicito, menu ELF/BIN, Run com startPaused e cache ligado a identidade ativa/conteudo. Passaram 32 inicializacoes pelo carregador TypeScript com Core/DLLs reais, alem de 60 do circuito, 32 IPC e 12 casos F411. Testes headless de selecao/cache/falhas/legado e regressao da extensao passaram. Insercao visual, corpus/placas/perifericos, desempenho sustentado e os demais gates seguem abertos; o objetivo integral permanece ativo.

AVR R07: [insercao visual](AVR_INSERCAO_VISUAL_R07.md) acrescenta paleta/Command Palette, consulta fria de modelo/pinos e insercao com rollback. Passaram assistente/firmware com o executavel oficial Core MSVC (32 inicializacoes), regressao Core (60 circuito, 32 IPC, 12 F411), compilacao/regressao da extensao e renderer/paleta reais em navegador headless. Capturas corrigiram o fallback de resistor e campo QEMU indevido. O perfil continua GPIO experimental; placas/ISA/perifericos/corpus, instalacao, composicao, desempenho e os demais gates do objetivo integral permanecem abertos.

AVR R07/R04: [confirmacao de IRQ concluida](AVR_CONFIRMACAO_IRQ_R07.md) acrescenta recibo opcional por token e entrega ao Board no instante aceito, preservando ABI anterior. Passaram 63/63 opt-in e 55/55 padrao em GCC/MSVC, 112 casos Scheduler, 20 controles, cruzamento de compiladores, recusas/compatibilidade de provider anterior e regressao Core com DLLs antigas/novas. E pre-requisito identificado no estudo Timer0; registradores/clock/prescaler/fontes do timer e millis/Arduino ainda nao foram implementados. O objetivo integral segue ativo.

AVR R07: [contador interno Timer0](AVR_TIMER0_CONTADOR_R07.md) implementa registradores, prescaler livre, Normal/CTC/Fast PWM sem saídas, flags/W1C/máscaras, reconhecimento individual e deadline no modelo C11. Passaram 64/64 testes do engine por compilador GCC/MSVC, 20 controles negativos e casos de fronteira/particionamento até UINT64_MAX. Ainda não está ligado ao Core/editor nem executa firmware Arduino; origem temporal, MMIO/wakeups/IRQ no circuito e os recursos ausentes precisam dos próximos gates. Não houve benchmark nem solução da regressão IRQ100k. O objetivo integral segue ativo.

AVR R07/R04: [Timer0 no Core](AVR_TIMER0_CORE_R07.md) liga contagem/flags/IRQ ao componente existente, com época local, conversão racional de 16 MHz, módulos de byte, wakeups e recibo de entrada. Passaram 256 épocas Timer0 positivas, quatro falhas de recurso ausente, quatro recusas do provider anterior sem recibos, mais 60 épocas GPIO, 32 IPC e 12 casos F411. Foram ensaiados dois chips/quatro modos/fatores/troca/Livre/origens/reinícios, carga RC e providers cruzados. Controles e build oficial têm evidência própria; Arduino/millis, PWM físico, demais capacidades, throughput e todos os gates restantes continuam abertos. O objetivo integral segue ativo.

AVR R07: [relógio fracionário em C](AVR_RELOGIO_C_R07.md) amplia MOV/MOVW/ADIW/SBIW e executa programa próprio com CRT, ISR Timer0, CLI/SREG, carry de 32 bits, fração e GPIO. Passaram 65/65 testes GCC/MSVC, oito controles novos, 60 épocas C no Core e a regressão Timer0/GPIO/IPC/F411. Não é core Arduino/millis aprovado; corpus/ISA/periféricos/placas, desempenho e todos os demais gates continuam abertos. O objetivo integral segue ativo.

R04/R10: [avanco nulo do relogio](RELOGIO_ZERO_R10.md) evita divisao em consultas sem ciclos, preservando validacao/fase/erros. Passaram 65/65 testes GCC/MSVC e a matriz Core atual. Em sete pares IRQ100k com provider/ELF exatos comuns, a mediana passou de 0,24988x a 0,26047x (4,2% observado). Continua abaixo de tempo real; a regressao historica e o objetivo integral permanecem abertos.

R10: [perfil de fases IRQ100k](PERFIL_FASES_IRQ_R10.md) acrescenta instrumento privado reproduzivel, com seis execucoes funcionais e dois intervalos de amostragem. A fronteira run representa cerca de 64% do pump estimado, incluindo validacao/provider/callbacks; consultas de entrada/IRQ e account ficam em torno de 8%/7%. Os escopos sao inclusivos e nao equivalem a ganho de throughput. O proximo alvo e separar entrada nativa e execucao sem ampliar grants do circuito antes da prova temporal. O objetivo integral segue ativo.

R10: [grants nativos isolados](GRANTS_NATIVOS_R10.md) confirma amortizacao de chamadas num laco Thumb sem MMIO: 35 casos verificaram estado/ciclos, com mediana de 815 ns/instrucao para grant 1 e 8,1 ns para 256. Isso nao amplia grants do Core nem mede aplicacao/IRQ; a proxima etapa exige contrato de fronteiras observaveis e comparacao de traces. O objetivo integral segue ativo.

R04/R10: [fronteira MMIO](FRONTEIRA_MMIO_R04.md) verifica seis grants com callbacks que pedem exit e confronta ciclos/PC/registradores. A leitura ja foi consumida ao retornar, impedindo tratar o yield atual como pausa anterior ao acesso. Passaram tambem os 35 casos sem MMIO; requisitos de suspensao/visibilidade/cancelamento foram registrados. Nenhuma nova capacidade ou batching foi habilitado no Core. O objetivo integral segue ativo.

R04/R10: [rearme sem pump vazio](EMPTY_PUMP_R10.md) implementa uma opção experimental desligada por padrão, sem aumentar grants. Core, 67 HAL, 52 SysTick e entradas com controle negativo passaram. Sete pares por frequência no mesmo executável observaram +11,78% a 100 kHz (0,253713x para 0,283613x), ainda abaixo de tempo real. Próxima ação: equivalência ampliada de observadores, cancelamento e ordenação no mesmo instante antes de habilitar por padrão. Velocidades globais e a auditoria integral continuam abertas.

Revisão R04/R10: o [ensaio de observadores](ORDEM_OBSERVADORES_R04.md) encontrou mudança de FIFO no experimento anterior. O guarda agora considera eventos quiet no instante atual. Passaram 192 pares GCC/MSVC a 16/12 MHz e a campanha integrada reconstruída (Core, 67 HAL, 12 entradas/controle negativo e 52 SysTick). Dois blocos de sete pares por frequência preservaram contadores, com IRQ100k ligada perto de 0,286x; a alta dispersão impede aceitar ganho sustentado. A opção continua desligada por padrão. Próximos gates: concorrência externa, observadores/produtores adicionais e diagnóstico da dispersão, além dos demais requisitos da auditoria integral, que permanece ativa.

R01/R04/R10: [Stop externo](CANCELAMENTO_EXTERNO_R04.md) amplia a matriz para 384 pares GCC/MSVC, incluindo preparação, progresso, callback MMIO ativo e WFI. Pedido duplo de outra thread, acesso direto recusado, commit antes de retirada, leases e pedido tardio passaram; a repetição reutilizou executáveis por hash, sem recompilar fontes idênticos. O controle negativo sem wake foi rejeitado pelo timestamp de parada. Não houve mudança do produto ou medição nova de desempenho. Permanecem corrida livre close/Stop, falhas parciais, produtores/observadores adicionais, soak e todos os demais gates da auditoria; opção ainda desligada por padrão.

R07: [lógica de bytes e C no circuito](AVR_LOGICA_C_R07.md) acrescenta AND/OR/ANDI/ORI/COM/SWAP, com cerca de 88,9 milhões de casos ISA por compilador e 12 controles negativos. Passaram 66/66 GCC/MSVC, 38.912 execuções C novas via loader/API e 60 épocas no Core reconstruído, com sete resultados em RAM e PB5 em 4,807692 V/0 V entre épocas. As regressões Timer0/relógio/GPIO/IPC/F411 passaram com os providers novos. É avanço funcional, sem medição nova de throughput ou aceite de placas/ISA completa. Arduino, demais periféricos/instruções, comparação independente e todos os demais gates da auditoria seguem abertos.

R09: [captura temporal de áudio](AUDIO_CAPTURA_R09.md) acrescenta entrada diferencial nativa, impedância de 8 Ω por padrão, grade racional e histórico limitado com retenção por ACK. Passaram positivos GCC/MSVC, oito controles negativos, 56 épocas no Core a 44,1/48 kHz nos fatores e trocas, e IPC real com 8.191 amostras sem perda após carregar a biblioteca. As regressões AVR/F411 passaram. Isso entrega aquisição temporal; reprodução acelerada, política de pitch, consumidor na interface, corpus misto com áudio e throughput sustentado permanecem abertos. A meta integral da auditoria continua ativa.

R09: [janela, WAV e reprodução da gravação](AUDIO_INTERFACE_R09.md) conecta o histórico à Webview com recibos após armazenamento, timestamps uint64 exatos e limite explícito sem descarte silencioso. Passaram sete cenários Core/Extension, 57.337 amostras e WAVs idênticos, 96 mil amostras no navegador e medições de reprodução/tom. O reinício de circuito DC sem mudanças foi corrigido; o teste rejeita o binário anterior. A matriz Core AVR/F411/áudio e as regressões de instrumentos passaram novamente. Áudio ao vivo sincronizado, gravação contínua em disco, corpus misto com áudio, desempenho sustentado e os demais gates da auditoria continuam abertos. A meta integral permanece ativa.

R09: [arquivo contínuo e recuperação](AUDIO_DISCO_R09.md) confirma lotes após sincronização, preserva uint64/double, limita escrita/progresso e drena a cauda congelada antes da reconstrução. Passaram 17 milhões de amostras, 222 cortes do bloco final, falhas de escrita/sync, recuperação após encerramento forçado, CSV/WAV e sete cenários com Core real (143.713 amostras). Core/providers foram reutilizados por hash, sem mudança ou recompilação. Monitoramento sonoro ao vivo, corpus misto com áudio, soak do sistema completo, throughput sustentado e demais gates da auditoria seguem abertos. A meta integral continua ativa.

R09, etapa posterior: [monitoramento ao vivo](AUDIO_AO_VIVO_R09.md) acrescenta AudioWorklet, assinatura independente, fila limitada e pausa/Stop/fatores/Livre. O fator exibido é o solicitado; o monitor reamostra e altera o tom. A aprovação funcional é separada da cadência: faltas e redução do avanço com áudio ativo permanecem pendências de desempenho. O contrato, os ensaios reais e seus limites estão no documento vinculado. A meta integral continua ativa.

R09: [progresso da pré-carga e medição](AUDIO_PRE_CARGA_R09.md) corrige uma espera circular entre alvo de pré-carga e admissão de página. Quatro casos no Worklet real distinguem a expressão anterior da corrigida, na partida e após faltar dados. A fila mantém 8.192 amostras. As consultas ao tempo virtual agora têm limites monotônicos; medições/latências de leitura e ACK são preservadas separadamente da análise do navegador. A regressão completa passou, mas o gate de cadência continuou false: o próximo alvo é o consumidor de gravação/IPC. IRQ100k, corpus misto com áudio, soak e demais gates seguem abertos; a meta integral continua ativa.

R09: [páginas e arquivo V2](AUDIO_PAGINAS_R09.md) amplia a gravação para páginas de 4.096 e preserva leitura de V1 com golden anterior. Passaram recuperação/falhas/17 milhões de amostras e Core/IPC/Worklet/VS Code. Seis fixtures comparativos em ordem invertida observaram, com monitor, mediana Livre 4,451x→6,460x e menor backlog; isso não certifica throughput sustentado. O gate de áudio contínuo segue false e o trecho inicial de 3x ficou em 2,345x. Próximo alvo: intervalo de consulta de 60 ms sem monitor versus ring de 56,89 ms a 48 kHz/3x. A meta integral continua ativa.

R09: [consulta periódica no host](AUDIO_PUMP_HOST_R09.md) separa aquisição e timer visual, com horizonte derivado de taxa/fator e cancelamento por ciclo de vida. Os testes cobrem um timer, callbacks/promessas antigos e arquivo que recebe novas amostras sem pedido/recibo do navegador. A regressão completa passou e quatro fixtures comparativos observaram mediana de 3x sem monitor 2,470x→2,816x; outras colunas têm variação e Livre com monitor ficou menor. O gate de áudio contínuo segue false. Transporte/transições, custo, soak e demais gates da auditoria permanecem abertos; a meta integral continua ativa.

R09: [histórico sem segunda serialização](IPC_HISTORICO_R09.md) usa payload tipado já serializado, mantendo validação de texto legado, bytes do protocolo 2, orçamento e ACKs. Passaram 1.029 casos GCC/MSVC, matriz Core AVR/F411/áudio, extensão, instrumentos e arquivo longo. O teste de ocupação do ring foi corrigido para usar o menor ACK, com regressão determinística e objetos comuns preservados. No perfil, serialização normalizada Livre com monitor caiu de 17,285 para 0,279 ms/MiB; a mediana observada sem instrumentação passou de 5,661x para 7,881x. São janelas curtas antes/depois, sem ganho universal ou aceite sustentado; o gate de áudio contínuo segue false. A meta integral continua ativa.

R04/R10: [oráculo inteiro e IRQ atual](RELOGIO_ORACULO_R10.md) acrescenta 53.420 casos por variante/compilador, 1.068.400 comparações em GCC/MSVC e oito controles negativos. Um candidato de avanço por um ciclo foi retirado por ganhos/perdas mistos; o relógio aceito permanece idêntico. O benchmark com os objetos atuais do Core confirmou todos os atendimentos e mediana IRQ100k de 0,2534x em sete processos, ainda abaixo de tempo real. A evidência não resolve a observação histórica de outro caminho; próximo gate é a fronteira nativa/MMIO sem adiantamento de estado. A meta integral continua ativa.

R04/R10: [publicação sem avanço](PUBLICACAO_RELOGIO_R10.md) evita uma seção de escrita sem alteração de valores após captura e validação da topologia, mantendo contabilização, despacho de timers e grants. Passaram 916 unidades nativas reconstruídas, 20 processos de clientes GCC/MSVC nos dois relógios, 450 mil casos de contrato com dez controles negativos, oito processos da recomposição parcial e 67 cenários HAL com traces iguais no Core atual. O runner corrige PATH nativo e vincula o include atualizado à receita/recomposição. Nos catorze pares finais, a mediana IRQ100k passou de 0,253073x para 0,256253x, com outliers preservados; é ganho pequeno observado, sem aceite sustentado ou solução da regressão histórica. A meta integral permanece ativa.

R04/R09: [circuito misto checked](MISTO_CHECKED_R09.md) liga FPGA/GHDL e CLP reais ao F411 checked, em modo exclusivo e serviço de um core. Passaram 14 cenários nos seis fatores/troca, 112 amostras iguais, 28 retenções e dois controles negativos, além da regressão FPGA/CLP. O teste respeita a ordem de encerramento do serviço e reutiliza por hash os 80 objetos comuns e providers; não altera o produto. Áudio, consumidor gráfico completo, múltiplos MCUs/reinício/soak misto, capacidade sustentada e demais gates da auditoria continuam abertos; a meta integral permanece ativa.

R01/R04/R09: [reinício misto](REINICIO_MISTO_R09.md) corrige o Clock que mantinha um agendamento eliminado pelo reset do Scheduler. A reprodução anterior falhou como esperado; passaram 20 resets em GCC/MSVC e 20 execuções da sessão com plano reutilizado e borda/tensão em 500.000 ns. O Core foi reconstruído em pasta nova e sua matriz AVR/F411/captura/IPC passou. O serviço misto passou em sete cenários com três épocas cada, 168 amostras iguais, 42 retenções, thread proprietária preservada e leases anteriores retirados. O teste reinicia FPGA/CLP explicitamente pelas APIs existentes. Soak, áudio misto, múltiplos MCUs, consumidor gráfico, desempenho sustentado, IRQ100k e demais gates seguem abertos; a meta integral continua ativa.

R01/R04/R09: [idle de coorte](IDLE_COORTE_R04.md) habilita consulta/planejamento no serviço de dois M4 e conserva fase/FIFO, incluindo timer nativo que consome zero ciclos. Passaram 916 unidades nativas reconstruídas, 20 clientes, 144 pares GCC/MSVC a 16/12 MHz, 1.728 sessões lógicas e 67 casos HAL. A cadeia CLP → F411 A → F411 B → FPGA real passou em 21 épocas: 168 amostras por MCU, 42 limites verificados nos dois e dois controles de eco interrompido. As regressões de um MCU/reinícios e FPGA/CLP também passaram. O último build isolado reutilizou por hash 79 dos 80 objetos comuns. São gates finitos; clocks independentes, demais produtores, áudio misto, interface, soak/RSS, taxas sustentadas/IRQ100k e todos os demais alvos/distribuição permanecem abertos. A meta integral continua ativa.

Xtensa R06: [execucao limitada LX6/LX7](XTENSA_EXECUCAO_R06.md) acrescenta runner sobre o TCG existente, sem reescrever o tradutor. Passaram quatro processos (dois cores de cada chip em separado), 201.388 unidades icount por processo, dez orcamentos, MMIO com timestamps conferidos em C/Python, saida por outra thread, break/step e WAITI; seis controles negativos detectados. Referencia preservada por 698 hashes; 446 dependencias das novas compilacoes vinculadas. Provider checked/Core, ciclo de vida, boot/ESP-IDF, IRQ/wakeup, multicore simultaneo e os demais gates continuam pendentes.

Xtensa R06: [grafo proprio sem placa legada](GRAFO_XTENSA_R06.md) acrescenta CPU/clock/memoria privados, estado TIE LX7 e IRQ externa apos WAITI. Passaram 12 processos (LX6/LX7, core selecionado 0/1, 12/160/240 MHz), seis controles negativos e regressao legada com quatro processos/seis controles. Memoria privada e aliases compartilhados conferidos; 12 pares conservaram PC/A2 e timestamps MMIO. Realizados/falhos ficam fixados: retirada/restart, provider checked/Core, boot/ESP-IDF, multicore simultaneo e o restante da auditoria seguem abertos.

Xtensa R06: [retirada terminal dos grafos](RETIRADA_XTENSA_R06.md) acrescenta quiescencia/IRQ/timers, retirada principal/ER, join RR, limpeza de TB/detector de loops e liberacao de CPU/grafo com guardas RCU. Passaram 12 processos com retirada (24 CPUs/grafos, 48 espacos, 24 caches de salto), regressao de 12 grafos sem retirada e quatro placas legadas; 18 controles negativos detectados. Leitor antigo, referencias externas e listener estrangeiro impediram liberacao antecipada. O fix de armazenamento de AS usa nos RCU separados, como no ARM. Reinicio/unload global, provider checked/Core, rollback parcial e o objetivo completo permanecem abertos.

Xtensa R06: [ELF direto no Core](XTENSA_ELF_CORE_R06.md) liga metadados CPU v3 ao grafo e acrescenta carregamento estático LX6/LX7, preservando o PC ímpar. Passaram 87 casos por compilador GCC/MSVC, quatro planos idênticos e oito execuções reais TCG dos planos em core selecionado 0/1. As regressões ARM/AVR e o Core completo passaram em builds isolados. O host pede `tcg-xtensa`, sem fallback ARM. É uma fronteira de carregamento: provedor checked/runtime Xtensa, boot ESP-IDF/ROM/Flash, periféricos, multicore simultâneo, reinício/unload, desempenho sustentado e a auditoria integral continuam pendentes.

Xtensa R06: [dono direto](XTENSA_DONO_DIRETO_R06.md) executa TCG/MMIO na thread chamadora, com hooks de criação/kick próprios e prepare/process explícitos. Passaram 24 processos LX6/LX7 × core selecionado 0/1 × 12/160/240 MHz × thread principal/secundária e seis controles negativos. A retirada comprovou 48 CPUs/grafos, 96 espaços e 48 caches, com barreira após callback/TLS e recusas por leitores/referências/listener. A regressão RR conserva join real; os oito ELF continuam passando. Bootstrap/tabela checked, sessões/Scheduler, tempo ocioso/timers, restart/unload, boot real/periféricos, multicore simultâneo, IRQ100k e os demais gates da auditoria permanecem abertos. A meta integral continua ativa.

Xtensa R06: [instâncias e mapas](XTENSA_INSTANCIA_MAPAS_R06.md) compõem descritor, dono direto, buffers RAM/MMIO, controles e retirada rastreada. Passaram 24 processos (16 ELF, oito sem mapas), 32 execuções de firmware em núcleos com memória independente e oito controles negativos; a regressão totaliza 72 normais/26 negativos. Permissões R/W/X, subpáginas aquecidas, barramento nativo, debug sem MMIO e invalidação de alias foram verificados. Fechar uma instância conserva a outra executável; RCU/pins retêm buffers antes do descarte final. O mapa comum ainda não substitui o ARM antigo. Bootstrap/tabela checked, sessões completas no Core, relógio/timers/idle, rollback/restart/unload, boot real/periféricos, multicore simultâneo, desempenho e o objetivo integral continuam abertos. A meta permanece ativa.

Xtensa R06: [provedor checked no Core](XTENSA_CHECKED_CORE_R06.md) acrescenta tabela v2/bootstrap exclusivo na thread dona, relógio racional e WAITI/CCOMPARE. Passaram 16 processos de sessão/loader GCC/MSVC e 24 circuitos reais nos seis fatores e duas origens; a regressão reconstruída do Core passou em 280 processos, preservando referências e 79/80 objetos comuns. A expectativa inicial de timer foi rejeitada por ignorar o yield nativo e a borda de conclusão MMIO; o oráculo agora os deriva explicitamente. Metadados/create/close permitem unload antes de ativar, inclusive em thread que termina; após start a DLL fica fixada e a segunda ativação é recusada. São um core 0/boot por processo, frequência fixa e GPIO de laboratório. Serviço/restart/unload/rollback, multicore, boot ROM/Flash/ESP-IDF, periféricos reais, distribuição, desempenho/IRQ100k e os demais gates continuam abertos. A meta integral permanece ativa.

R01/R06: [serviço Xtensa reutilizável](XTENSA_SERVICO_CORE_R06.md) oferece épocas de firmware no core retido, limpeza arquitetural explícita e mapas/callbacks fechados por recibos RCU, com clock/geração contínuos. O Core seleciona ARM/Xtensa pelo modelo e consulta as capacidades pela tabela CPU. Passaram 2.112 épocas em 16 processos GCC/MSVC, incluindo sequências de 1.000 para LX6/LX7, e 72 firmwares em 24 circuitos nos seis fatores. Repetiram-se o perfil exclusivo (16 sessões/24 circuitos) e 280 regressões do Core. Continua sendo um core 0/serviço com frequência fixa e bootstrap terminal; multicore, rollback/unload/restart nativo, boot ESP-IDF/IPs reais, RSS/soak completo, distribuição e desempenho/IRQ100k permanecem abertos. A meta integral segue ativa.

R01/R04/R06: [dois núcleos Xtensa e RAM coerente](XTENSA_DOIS_CORES_R06.md) ampliam o bootstrap/serviço para dois grafos compatíveis, com gerações/fechamentos separados e vistas de um mesmo RAMBlock. Passaram 16 processos/64 pares de épocas LX6/LX7 em GCC/MSVC, incluindo PRID, RAM, escrita guest que invalida TB do vizinho e rebind antes do fim do outro core; quatro controles com blocos separados detectam código obsoleto. O Core passou em 24 coortes/três épocas (144 firmwares) nos seis fatores/duas origens, mais os perfis anteriores e 280 regressões ARM/AVR/áudio/IPC. O oráculo distingue a fase do núcleo que efetua idle e a do vizinho rejoined no deadline inteiro. São núcleos intercalados na thread dona, não TCG host paralelo. Boot/IPC/IRQ/cache reais do SoC, ESP-IDF, rollback/restart/unload, distribuição, soak/RSS, desempenho/IRQ100k e os demais gates continuam abertos. A meta integral permanece ativa.

R04/R06: [matriz e interrupções por software ESP32](ESP32_IRQ_CORE_R06.md) acrescentam modelo C próprio LX6/LX7 e adaptadores compartilhados no Core. Passaram 10.752 combinações por compilador GCC/MSVC, dois testes CMake por toolchain e 48 processos novos no circuito (144 pares/288 firmwares), com IRQ nativa de ida/volta, ACK, tensão e retirada de leases. Os traces coincidem nos seis fatores, duas origens e idle ligado/desligado. Foi corrigida a repetição de notificações que prendia o tempo virtual em 257 ns; os diagnósticos rejeitados foram preservados. Repetiram-se 72 processos Xtensa e 280 regressões do Core, reutilizando a DLL nativa por hash. GPIO completo/boot/ESP-IDF, IRQ aninhada, demais IPs, rollback/restart/unload, distribuição, soak/RSS, desempenho/IRQ100k e os demais gates seguem abertos. A meta integral continua ativa.

R04/R06: [GPIO/IOMUX elétrico ESP32](ESP32_GPIO_CORE_R06.md) acrescenta C11 próprio de bancos/seleção/pads/IRQ e um único dono elétrico compartilhado pelas CPUs, inclusive após parar seu firmware. Passaram 20.224 combinações de saída e 7.584 casos de IRQ por compilador GCC/MSVC, 48 processos novos no Core (144 pares/288 firmwares), 120 regressões Xtensa e 280 ARM/AVR/áudio/IPC. A publicação de entradas da coorte antes da primeira unidade guest corrige um atraso de borda no despertar simultâneo; os traces GPIO completos coincidem nos fatores/origens/idle. Passaram também 288 processos ARM e o circuito real de dois F411/FPGA/CLP, sete cenários/três épocas, 168 amostras e 42 limites por MCU. Doze cenários ARM coincidem com o commit anterior; duas diferenças com o histórico R04 mais antigo já existiam naquele commit e continuam como pendência temporal registrada. ROM/boot/ESP-IDF, placa/UI completa, RTC/USB/demais IPs, restart/unload/rollback, distribuição, soak/RSS, desempenho sustentado/IRQ100k e os demais gates continuam abertos. A meta integral permanece ativa.

R04: [ordem lógica perante saídas nativas sem progresso](HOST_EXIT_ORDEM_R04.md) corrige a reinserção de CPU após `EXIT` sem ciclos/instruções/MMIO. A sonda causal reproduz a inversão de SysTick nos binários anteriores; 336 processos atuais conservam seus traces perante sete posições/rajadas em dois compiladores, clocks e caminhos de idle. Dezesseis controles verificam yield de FRONTIER por contadores de cada CPU, oito grupos detectam a reordenação anterior e oito rajadas de 17 verificam erro limitado e retirada. Repetiram-se 144 pares de idle ARM (1.728 sessões), 168 processos Xtensa, 280 regressões do Core e sete cenários reais com dois F411/FPGA/CLP. Os provedores nativos foram reutilizados por hash. A sequência exata dos EXITs do histórico R04 não foi reconstruída; não há medição nova de throughput/IRQ100k. Boot/ESP-IDF, periféricos/UI completos, sete famílias, restart/unload/rollback, distribuição/licenças, soak/RSS e os demais gates continuam abertos. A meta integral permanece ativa.

R04/R10: [rearme sem trabalho por padrão](PUMP_PADRAO_R10.md) promove o guarda corrigido no perfil exclusivo contínuo, preservando o seletor do caminho anterior e os caminhos serviço/coorte/AVR planejado. Passaram 384 cenários nos modos desligado/ligado/padrão (1.152 processos GCC/MSVC), com traces exatos e contadores que demonstram a ativação, mais quatro controles negativos de Stop. O Core atual passou em 168 processos Xtensa e 280 regressões ARM/AVR/áudio/IPC. Quatorze pares por frequência, no mesmo binário e sem compilação concorrente, observaram ganhos de 8,29%/11,07%/12,75% a 1/10/100 kHz; a 100 kHz a mediana ligada foi 0,289351x, com dois pares mais lentos. Não há descarte de IRQs nem aumento de grants. IRQ100k em tempo real, a comparação causal com 1,11x/1,71x históricos, taxas sustentadas globais, hardware/boot/periféricos, lifecycle completo, distribuição e os demais gates seguem abertos. A meta integral permanece ativa.

R08: [Cortex-M3 real e armazenamento SAM3X8E](SAM3X_CORE_R08.md) acrescenta seleção nativa explícita M3/M4F e loader ELF/BIN no Core, sem herdar periféricos STM32. O provedor integral recompilou 916 unidades; passaram 20 clientes M4F, 87 casos de loader por compilador, 48 processos M3/96 épocas e 288 processos no Scheduler nos fatores/origens/idle, com traces exatos. Serviços M3/M3, M4/M3 e M3/M4 passaram em 18 processos/1.170 sessões lógicas com clock comum. O Core atual passou em 168 processos Xtensa e 280 regressões; 67 HAL F411/F401 conservaram traces com a DLL ARM nova. O leitor nativo antigo foi atualizado para admitir perfis v3 sem periféricos; o primeiro oráculo M3 também foi corrigido para tratar FRONTIER como yield sem progresso. Snapshots M3 são recusados explicitamente. ROM/GPNVM, espelhos SRAM, PMC/EFC/PIO e demais IPs SAM, placa/UI, Arduino Due real, clocks independentes, lifecycle completo, soak/RSS, distribuição, desempenho/IRQ100k e todos os demais gates permanecem abertos. A meta integral continua ativa.

R08: [PMC/PIO SAM3X no circuito](SAM3X_PIO_CLOCK_R08.md) acrescenta dois IPs C11 próprios, gates A–D, prontidão/IRQ5, PIO elétrico/IRQ11–14, FWS nos dois bancos e WDT disable com escrita única. Corrige no Core a exigência indevida de reset a 16 MHz e a admissão tardia de IRQ após confirmar clock; o backend de uma CPU publica a cauda sub-ps de idle antes de aceitar CLOCK_SET, preservando a fronteira de pares. A composição nativa recompilou 916 unidades, com 20 clientes GCC/MSVC aprovados; passaram 48 processos M3 fixos/96 épocas e 48 processos do circuito/96 épocas, nos seis fatores, duas origens, exclusivo/serviço e idle 0/1, com traces virtuais idênticos. Passaram ainda 168 processos Xtensa, 280 regressões do Core e 67 HAL F411/F401 com a nova DLL ARM. Os 448 processos anteriores conservam seus provedores declarados; não representam 448 testes dessa DLL nova. Fonte, receita, comandos e logs textuais foram publicados. O startup é firmware próprio, não Arduino SAM; ROM/boot completos, filtros/sincronizador/AF, demais IPs, placa/UI, lifecycle completo, distribuição/licenças, soak/RSS, desempenho sustentado/IRQ100k e os demais gates continuam abertos. A meta integral permanece ativa.

R08: [startup SAM/CMSIS publicado](SAM3X_SDK_STARTUP_R08.md) executa os fontes fixados de reset, inicialização/cálculo de clock e linker do ArduinoCore-sam, com aplicação própria. Passaram 52 processos/104 épocas, incluindo RAM previamente corrompida e controle de entrada direta sem reset. A etapa seguinte, [fábrica/IPC e cliente TypeScript reais](SAM3X_IPC_R08.md), acrescenta seleção explícita `sam3x-pio-clock`, 103 pinos e carregamento de serviço pelo `CoreClient`. Passaram 14 processos/42 épocas com realimentação elétrica nos seis fatores/troca/idle, os 52 processos SDK com traces preservados, 16 regressões IPC AVR/32 épocas e três épocas no cliente TypeScript real, além da compilação do projeto e 17 casos unitários do cliente. Provedor ARM e ELF do SDK foram reutilizados por hash; não há medição nova de throughput. Arduino main/init/variante/bibliotecas, placa/paleta/persistência SAM, demais IPs, lifecycle nativo completo, licenças/distribuição, soak/RSS, IRQ100k e todos os demais gates continuam abertos. A meta integral permanece ativa.

R01/R08: [SAM3X no editor](SAM3X_EDITOR_R08.md) conecta paleta/comando, inspeção de 103 pinos, símbolo lógico a 3,3 V, serialização portável e seleção de firmware/provider local ao serviço. Passaram 14 processos/28 execuções do SDK oficial com projeto movido, reconstrução do Core e duas sequências Start/Stop nos seis fatores/troca/idle; 14 processos/28 execuções AVR preservaram o fluxo anterior. Cinco suítes unitárias e três cenários no navegador real verificaram 103/23/26 rótulos separados, firmware e encaminhamento da paleta, com superfície/tema VS Code simulados. O teste detectou e levou à correção da lista de comandos permitidos do host; múltiplos SAM com clocks independentes são recusados antes de carga parcial. Core/providers/ELF foram reutilizados por hash, sem compilação C/C++. Esse aceite cobre o componente experimental e projeto raiz; Arduino completo, mapa/funções da placa Due, demais IPs, GDB, lifecycle nativo completo, licenças/distribuição, soak/RSS, desempenho sustentado/IRQ100k e todos os demais alvos permanecem abertos. A meta integral continua ativa.

R01/R08: [Arduino SAM com USB e fronteira de boot](SAM3X_ARDUINO_FRONTEIRA_R08.md) compila 57 unidades, incluindo 56 fontes originais do Core/variante/libsam/USB e um sketch próprio, com CRT/bibliotecas/toolchain rastreados e `USBCON` preservado. A execução para no gate ID40 UOTGHS em `PMC_PCER1`, antes do construtor testemunha/setup do sketch; o boot Arduino permanece não aceito. O Core agora inclui periférico/endereço/offset/valor/tempo nos erros SAM. Passaram 24 processos/72 épocas de recusa esperada e recuperação de bindings, mais 26 processos/54 épocas de regressão PMC/PIO, SDK, IPC e AVR, com traces anteriores preservados. A sonda retém a alocação de RAM durante a inspeção após a falha; seu ponteiro inicial sem retenção foi corrigido. Provedor ARM foi reutilizado por hash e 79/80 objetos comuns permaneceram idênticos. O próximo domínio necessário é USB/UPLL/gate40, seguido das demais dependências reais da variante, incluindo rotas PIO e ADC. Não há aceite de sketches, USB completo, lifecycle nativo global, distribuição/licenças, soak/RSS, desempenho/IRQ100k ou conclusão da auditoria. A meta integral continua ativa.

R01/R04/R08: [UPLL/controle USB e mux inativo](SAM3X_USB_CONTROLE_R08.md) implementa modelos C11 próprios e descritor explícito de nove periféricos, sem alterar a seleção do perfil anterior. GCC/MSVC deram resultados iguais nas quatro suítes portáteis; passaram 52 processos/104 épocas do firmware próprio com IRQ5/40, 24 processos/72 épocas do Arduino original agora recusado no ADC ID37, 27 regressões/57 épocas, 14 processos/42 épocas pela fábrica/IPC nova e o contrato local do adaptador. Os traces virtuais permanecem iguais por modo/controle nos seis fatores/origens/idle. O mesmo ELF Arduino com `USBCON` foi preservado e completou os construtores, sem alcançar setup; o modelo admite controle device sem host e mux de produtores inativos, mantendo endpoints/FIFO/DMA/host e produtores ausentes recusados. A DLL ARM foi reutilizada por hash e 79/80 objetos comuns permaneceram idênticos. ADC/boot/corpus Arduino, transferências USB e máquina de estados completas, demais IPs, placa/GDB, lifecycle nativo global, distribuição/licenças, soak/RSS, desempenho/IRQ100k e todos os demais gates permanecem abertos. A meta integral continua ativa.

R01/R04/R08: [ADC e sketch Arduino original no Core](SAM3X_ADC_ARDUINO_R08.md) acrescenta conversão C11 temporizada, aquisição elétrica aceita, ganho unitário/10-12 bits, sequências, status/IRQ37 e descritor explícito de dez módulos. Passaram 48 processos/96 épocas do sketch próprio com os 56 fontes SDK intactos e USBCON, além de 118 processos/275 épocas de regressões e o contrato local: 167 processos Core/371 épocas e dez execuções portáteis GCC/MSVC. Setup/loop, A0=512, IRQ elétrica e tempo Arduino executam de verdade; os traces conservam a semântica virtual nos fatores/origens/modos/idle. O primeiro sketch foi diagnosticado com callback pendente em entrada baixa; a aplicação nova filtra esse aviso, sem alterar o SDK ou apagar status no modelo, e a fidelidade física dessa configuração IRQ permanece aberta. A coleta retomou 127 logs por hash após corrigir metadados legados, sem recompilar ou repetir os casos. Reutilizados a DLL ARM por hash e 79/80 objetos comuns. São 899 entradas textuais no pacote; não há fontes SDK, binários ou logs privados do PC. Corpus Arduino e modos ADC completos, IRQ37 nativa, fábrica/editor específicos do novo descritor, USB completo, placa/fidelidade física, demais IPs/alvos, lifecycle nativo global, distribuição/licenças, soak/RSS e desempenho sustentado/IRQ100k continuam abertos. A meta integral permanece ativa.

R01/R04/R08: [Corpus ADC, IRQ37 nativa e editor](SAM3X_ADC_CORPUS_EDITOR_R08.md) valida a aplica??o pr?pria com 56 fontes SDK intactos/USBCON: A0?A11 em 10/12 bits, 15 canais externos, sequ?ncia 7/14/0, IRQ37 atendida pelo M3 em WFI/IPSR53, dados/status e testemunhas el?tricas. Passaram 92 cen?rios/182 ?pocas: 48/96 nativos, 14/28 editor ADC, 24/48 corre??o de idle, dois/quatro negativos, tr?s/seis controles SAM/AVR e contrato local. Corrigido o coletor anterior: FAST_FORWARD era ignorado; HORIZON ? o nome real. O pacote anterior continua hist?rico, com a alega??o de altern?ncia idle retirada; os 24 casos idle-off foram repetidos com traces iguais. A sonda negativa ganhou carga de 1 MOhm; o pr?prio convidado j? tinha detectado a tens?o incorreta, e a carga torna o erro observ?vel pelo circuito. Reaproveitados 73 comandos por hash/proveni?ncia, com fontes das fases preservados e sem mudar o circuito nativo positivo; editor/negativos corrigidos s?o novos. Reutilizados a DLL ARM, a biblioteca de bridge byte id?ntica e 79/80 objetos comuns. Publicadas 1.338 entradas textuais, um fonte NUL escapado exatamente, sem SDK, execut?veis, imagens ou logs privados. Corpus/bibliotecas completos, modos ADC/USB/IPs restantes, placa/fidelidade f?sica, GDB, clocks independentes, lifecycle nativo global, distribui??o/licen?as/rebuild limpo, soak/RSS, desempenho/IRQ100k e demais alvos/integra??o global continuam abertos. A meta integral permanece ativa.

R02/A08 parcial: [recurso Windows próprio do provedor](RECURSO_PROVEDOR_R02.md) substitui o VERSIONINFO de aplicativo QEMU/ícone NSIS por RC textual próprio, tipo DLL experimental 0.1.0, preservando a versão/origem dos componentes QEMU retidos. A receita nova mantém 915 unidades e altera somente a unidade de recurso: 2.099 arquivos e reconstrução completa GCC de 916 unidades sem objetos nativos antigos, com 2.462 dependências na closure declarada. O recurso GNU é byte idêntico entre caminhos; RC/CVTRES MSVC também passou usando o mesmo conjunto de objetos/arquivos nativos GCC, sem alegar reconstrução nativa MSVC. Preservados 203 exports e sua ordem; passaram 40 casos dos clientes, 16 casos Arduino/32 épocas com traces e estados iguais (3x/Livre, exclusive/service, idle off/on) e quatro controles negativos. O replay congelado antigo não tinha a guarda -O acrescentada ao helper publicado; o teste revelou a ausência, e a receita corrigida recusa -O e jobs acima de dois antes de criar saída, com limite explícito independente de assert. A campanha foi repetida por completo com essa receita. Preservados diagnósticos de preprocessor, resposta de link incorreta, tentativa -O sem registro terminal e invocação sem PATH do SDK; nenhuma foi aceita. Publicadas 1.939 entradas textuais, sem DLLs/objetos, fontes SDK, imagens ou logs privados do PC. A referência e1c2 e seus marcadores permanecem intactos. Regeneração de configurações, provisionamento/fontes/notices/checkout limpo/CI, licenças, lifecycle global, sete plataformas, fidelidade física, soak/RSS, desempenho/IRQ100k e fatores globais FPGA/CLP/áudio/gráficos continuam abertos. A meta integral permanece ativa.

R10: [armazenamento interno de chamadas](ARMAZENAMENTO_CHAMADAS_R10.md) testa uma hipótese do custo de entrada ARM sem alterar produção. O benchmark recomposto com os 80 objetos Core aceitos confirmou contador negativo e 1/10/100 kHz; a amostra IRQ100k foi 0,28283x. A candidata privada recompila uma das 916 unidades e reduz Call de 240 para 88 bytes, preservando op/value fora da união porque o serviço relê o orçamento após escrever run. Passaram 20 clientes GCC/MSVC, legacy/rational e cinco modos. Em 14 pares no mesmo executável/ELF/descritor, sem profiling/compilação concorrente, todos os processos confirmaram 10.000 IRQs por janela e afinidade restaurada. As medianas dos dois blocos foram 0,284444x→0,285537x (+0,3844%) e 0,282908x→0,284361x (+0,5134%); apenas 7/14 pares foram mais rápidos, com razões 0,93151–1,12244. A alteração não foi promovida: não demonstra ganho consistente para justificar aliases adicionais. Publicadas 89 entradas textuais, incluindo dois preflights da sonda com include ausente, sem binários/fontes SDK/logs privados do PC. A evidência direciona o próximo trabalho à execução/entrada efetiva e às fronteiras anteriores aos efeitos observáveis; não autoriza ampliar grants no circuito contínuo. IRQ100k em tempo real, comparação causal histórica, fatores globais, sete plataformas, fidelidade, lifecycle, distribuição/licenças e demais gates continuam abertos. A meta integral permanece ativa.

R02/R04/R10: [comparação exata e fonte canônico do relógio](COMPARACAO_RELOGIOS_R04.md) acrescenta comparações diretas após validação para denominadores comuns/fase zero e gera o prefixo nativo a partir do fonte canônico, preservando o sufixo da ponte por hash. O prefixo anterior ainda não tinha o atalho zero já existente no Core; não se atribui a ele a regressão histórica inteira. Passaram 1.202.688 comparações de 200.448 pares em seis variantes GCC/MSVC e 41.208 verificações advance/edge zero, com três controles incorretos detectados. Reconstruídas 916 unidades e 2.462 dependências, sem objetos nativos antigos; 203 exports/recurso próprio iguais. O Core recompilou 126 passos: hashes brutos dos 80 comuns e 37 da bridge mudaram por metadados; cópias com depuração/checksums não integrantes da imagem/data COFF normalizados verificaram 80 identidades e apenas time.c.obj diferente na bridge. Os originais ficaram intactos e nenhuma cópia normalizada foi ligada. Retomado o build concluído, passaram 20 clientes, 12 Scheduler, 48 Arduino/96 épocas e 67 HAL com traces de referência iguais. Corrigido erro do runner na gravação da referência Git após loop sobrescrever seus argumentos; o contrato publicado foi repetido, com fontes anteriores preservados. IRQ100k não melhorou: em 56 janelas/quatro composições, a mediana completa nova ficou em 0,283972x/0,285215x versus 0,287342x/0,288074x nos dois blocos, queda observada de cerca de 1,17%/0,99%, sem descartá-la. Cada janela confirmou 10.000 IRQs; sem compilação/profiling concorrentes, afinidade restaurada e plano de energia preservado. Entrega de alinhamento/validação do relógio, sem alegar correção de desempenho; referências/marcadores anteriores intactos. Publicadas 2.336 entradas textuais sem binários, corpo da ponte/SDK ou logs privados do PC. Reconstrução/CI/licenças, sete plataformas, hardware/corpus completo, lifecycle, soak/RSS, IRQ100k e velocidades globais continuam abertos. A meta integral permanece ativa.

R02/R10: [admissão MMIO por instância](ADMISSAO_MMIO_R10.md) acrescenta capacidade ABI 1 experimental, opcional e desligada, com geração/revisão, restauração anterior ao callback e wrappers C++ com fallback. A composição opt-in preserva 203 ordinais e acrescenta 204; a definição legada conserva exatamente 203 exports. Passaram 96 processos C, 23 C++ (12 recusas antes de criar CPU), 147 do corpus e oito do editor com 28 épocas/14 históricos HAL idênticos. Recompiladas três unidades nativas/719 objetos reutilizados e Session/Service do Core. Em 56 janelas IRQ100k, razões pareadas medianas +0,164% exclusivo/−0,931% serviço, com dispersão alta: não há ganho nem correção do requisito, ainda perto de 0,29x. Scheduler mantém grants de um ciclo; reserva de fronteira, matriz ligada ampliada e integração do pacote de fontes permanecem pendentes. Publicadas 382 entradas textuais por pacote, com versão inicial preservada e publicador final normalizado. Sete plataformas, fidelidade, lifecycle global, rebuild/CI/licenças, soak e velocidades globais continuam abertos; a meta integral permanece ativa.

R10: [Scheduler discreto com MMIO assentado](SCHEDULER_ADMISSAO_MMIO_R10.md) integra a capacidade opcional por instância ao contrato de entradas previamente agendadas, com timer pós-assentamento, primeira borda e respeito a observadores quietos/arredondamento em ns. A opção permanece desligada; circuitos contínuos, serviços/coortes e AVR conservam os caminhos anteriores. Passaram 432 processos/5.616 observações quietas (nove programas, dois clocks, duas origens, seis fatores), seis controles negativos e oito processos do editor/28 épocas com históricos HAL idênticos. Foram observadas 312 recusas e lotes ALU de até 13 unidades antes do primeiro I/O, sem medição de throughput ligado. Três unidades de produto foram recompiladas/89 objetos reutilizados; a DLL nativa permaneceu fixa. No caminho desligado, 56 janelas IRQ100k deram mediana pareada −0,516% exclusivo/+0,776% serviço, com dispersão; todas confirmaram 10.000 IRQs e a carga continua perto de 0,29x. Publicadas 545 entradas textuais. Reserva contínua/entradas tardias, matriz ligada ampliada, desempenho sustentado, sete plataformas, fidelidade, lifecycle, soak, rebuild/CI/licenças/distribuição e velocidades globais permanecem abertos. A meta integral continua ativa.

R02: [preflight do perfil de admissão](PERFIL_ADMISSAO_PREFLIGHT_R02.md) fecha 14 payloads próprios (cinco anteriores, oito da capacidade e definição explícita de exports), materializa quatro inclusões e conserva v1/v2. Passaram 13 recusas do perfil antigo, 21 do novo e dez do pacote; cópia relocada de 1.694 arquivos conferida. Configuração/geração passaram (seis headers, 2.090 descritores, 287 comandos, 632 saídas e 1.427 grafos); a varredura congelou 2.165 dependências para 722 unidades. Publicadas 48 entradas textuais de preflight. A compilação integral continua na mesma campanha, com dois workers e sem objetos nativos antigos; link, exports e replay funcional ainda não foram aceitos. Os ramos novos do verificador/religação legada/runner C++ aguardam essa execução. SDK/fontes/notices/CI/distribuição, integração contínua, sete plataformas/fidelidade, lifecycle, soak e desempenho/velocidades globais permanecem abertos; a meta integral segue ativa.

R02: [reconstrução integral do perfil de admissão](PERFIL_ADMISSAO_REBUILD_R02.md) conclui o rebuild iniciado no preflight: 722 unidades novas, 2.326 arquivos materializados/gerados e 2.165 dependências, sem objetos nativos anteriores e com dois workers. Preservados 203 nomes/ordinais e acrescentado o lookup no 204; imports/recurso iguais. Religados os objetos novos com a definição legada, preservando seus 203 exports. Passaram 96 processos C, 23 C++, 432 Scheduler, 147 do corpus e oito do editor/28 épocas: 706 processos de campanha, incluindo referências e provedores artificiais. Os históricos HAL permaneceram iguais; Core/TS foram reutilizados por hashes nas composições declaradas. Perfil de 14 payloads/pacote de 1.694 arquivos intacto, 44 controles de preflight e 790 entradas textuais finais. Não há medição nova de throughput nem aceite do SDK independente/CI/licenças/distribuição, lookahead contínuo, sete plataformas/fidelidade, lifecycle ou soak e velocidades globais. A meta integral continua ativa.

R10: [contador coerente de serviço](CONTADOR_SERVICO_R10.md) remove a consulta `cycles()` duplicada em `account()` de serviços, conservando o contador absoluto da amostra e os checks de geração/clocks; acrescenta validação de tamanho/índice/bound/reservado. Exclusivo mantém sua consulta. Recompilada uma unidade, 91 objetos reutilizados por composição e provedor nativo intacto. Em 56 janelas IRQ100k/14 pares por backend, todas com 10.000 IRQs, mediana pareada +4,558% serviço (13/14) e −0,380% exclusivo (5/14), com dispersão alta e medianas do serviço perto de 0,30x. RAM e quatro controles de firmware passaram. Mais 237 processos MSVC cobrem oito amostras corrompidas recusadas na unidade 1, duas CPUs/idle/clocks fracionários e 24 cenários Xtensa; oito processos do editor/28 épocas conservaram os históricos HAL. Publicadas 339 entradas textuais. Não há aumento de grant, mudança de ABI ou lookahead contínuo. Tempo real/IRQ100k, comparação causal histórica, sete plataformas/fidelidade, lifecycle, soak/velocidades globais e SDK/CI/licenças/distribuição continuam abertos; a meta integral permanece ativa.

R07: [USART1 assíncrona do Leonardo](AVR_USART1_CORE_R07.md) estende o modelo
próprio ao banco 0xc8–0xce, PD2/PD3, linhas checked 24/25/26 e monitores
uart1, mantendo Uno no banco/IRQs anteriores. Leonardo passa a 20 regiões/
21 IRQs; Uno mantém 14/14. Passaram 85/85 testes Engine por compilador,
23.808 TX e RX por chip/compilador, quatro positivos e 52 controles negativos
com Werror/WX. O fechamento soma 334 cenários/648 épocas: 232 seriais
herdados com executáveis/providers preservados e 102 regressões selecionadas
novas, incluindo todos os canais ADC 32U4 single/free-running. A regressão
identificou contagem antiga no teste Timer1; corrigida somente essa expectativa,
recompilados seus testes GCC/MSVC e conferidas bibliotecas host idênticas por
hash. O relatório separa herança de execução nova; 1.482 combinações históricas
não repetidas, replay completo opcional e soak integrado pendentes. Serial1
Arduino 1.8.8 usa CRT/main próprio, sem patches; USB/startup completo permanecem
abertos. Publicadas 477 entradas textuais, sem binários, SDK ou logs privados
do PC. Não há medição de throughput nem correção de IRQ100k nesta fatia.
Sete plataformas/fidelidade, lifecycle terminal, soak/RSS, SDK/fontes/notices/
CI/distribuição e velocidades globais continuam abertos. A meta integral
permanece ativa.

R10: [contrato de reserva contínua](RESERVA_CONTINUA_CONTRATO_R10.md) mede a
diferença entre restaurar estado no presente e desfazer tempo especulativo.
Doze processos GCC com as duas definições de exports da DLL ARM aceita,
em 12/16/168 MHz e relógio racional, recuperam registradores/contador, mas
mantêm o instante posterior. Copiar/invalidate/reexecutar os 128 KiB de
SRAM conserva o resultado e cobra tempo novamente. Passaram 24 recusas
atômicas por blob inválido/nível IRQ divergente; seis requisitos prospectivos
de rollback falham como esperado. Publicadas 17 entradas textuais, sem
rebuild nativo/Core ou alteração do provedor. O contrato agora exige domínio
especulativo fechado, relógios/filas/controladores/memória, efeitos retidos,
entrada tardia e cancelamento preservados antes de promover grants maiores.
Não há rollback implementado nem medição nova de throughput. Os gates
de IRQ100k, sete plataformas/fidelidade, lifecycle, soak/velocidades globais
e SDK/fontes/licenças/CI/distribuição continuam abertos; a meta segue ativa.

R10: [reserva privada do relógio nativo](RESERVA_RELOGIO_NATIVO_R10.md)
implementa token, congelamento global, aborto próprio/fase e confirmação
num domínio racional de uma CPU sem timers, com publicação de run adiada.
Três processos executam guest real, abortam e repetem CPU/SRAM no mesmo
tempo virtual, incluindo frações em 12/168 MHz; 132 recusas e cinco mutantes
detectam omissões de restore/fase/freeze/token/cancelamento. Três regressões
conservam o load anterior: 11 processos no total. Cada variante recompila
uma unidade nativa e reutiliza 721 por hash; seis DLLs privadas, sem promover
o provedor ou modificar SDK/objetos aceitos. Publicadas 26 entradas textuais.
É uma primitiva experimental, sem checkpoint agregado, timers ativos, Core,
MMIO/DMA/peers ou reserva de produtores. IRQ100k, velocidades/soak globais,
sete plataformas/fidelidade, lifecycle terminal e SDK/fontes/notices/CI/
distribuição continuam abertos. A meta integral permanece ativa.

R10: [checkpoint ARM agregado](CHECKPOINT_ARM_AGREGADO_R10.md) junta a reserva
de relógio ao plano CPU/NVIC/SysTick/DWT e ao journal dos mapas graváveis.
Valida antes de executar e, no aborto, só aplica commits prevalidados após
resolver o relógio; conserva o pedido de saída e o contrato anterior de load.
A composição privada bloqueia mutações/close e intercepta MMIO nativo/host;
MMIO diferido exige aborto. Passaram 12 cenários em 12/16/168 MHz, três
regressões e cinco mutantes: 20 processos. Compara 16 registradores e 128 KiB
em duas vistas, repete CPU/SRAM e executa código restaurado. Corrigido o
probe de uma instrução que não detectava TB obsoleto; o de 16 detecta o
mutante sem flush. Cinco unidades recompiladas, 716 objetos base e um clock
anterior reutilizados por hash, com uma unidade extra por mutante. Publicadas
42 entradas textuais. Sem promoção, Core/grants, timers ativos, DMA/IRQ tardia,
coortes ou throughput. Sete plataformas/fidelidade, lifecycle, velocidades/
soak globais e SDK/fontes/notices/CI/distribuição seguem abertos; meta ativa.

R10: [janela com SysTick ativo](ACTIVE_SYSTICK_CHECKPOINT_R10.md) admite
somente até o próximo prazo nativo, incluindo fase racional e a unidade
que alcança a borda; impede executar a seguinte antes da resolução. O aborto
valida e conserva o ptimer na fila, sem rearme. Nove processos em 12/16/168
MHz comparam referência de uma unidade, aborto/repetição e confirmação:
16 registradores e os 128 KiB coincidem por frequência, com cinco handlers
no final. A IRQ fica pendente somente depois de confirmar/despachar.
Testemunha em empate verifica ordem; dois mutantes detectam requeue e
limite uma unidade cedo. Mais 15 regressões: 26 processos. Três unidades
recompiladas/719 objetos reutilizados por hash e 43 entradas textuais.
Sem promoção, Core/produtores/observadores, coortes, DMA/entrada tardia,
WFI reservado ou throughput. Sete plataformas/fidelidade, lifecycle,
velocidades/soak globais e SDK/fontes/notices/CI/distribuição continuam
abertos; a meta integral permanece ativa.

R01/R10: [capacidade de checkpoint na sessão Core](CHECKPOINT_API_CORE_R10.md)
acrescenta tabela opcional versionada, geração/token, estado próprio real,
budget/deadline e linha IRQ após commit. CheckedCpuSession valida a tabela e
expõe query/begin/resolve com thread dona e outputs preservados. Passaram
18 processos GCC/MSVC comparando referência/aborto/confirmação em três
frequências, dois sem capacidade, dez rejeições de metadados antes de create
e 24 regressões: 54 processos, com RAM completa e 16 registradores idênticos
por frequência. Preservados 204 ordinais; lookup novo no 205, imports iguais.
Corrigido guard NOMINMAX de Session/Service para compilar com o SDK GCC.
Três unidades nativas recompiladas/719 reutilizadas, wrappers standalone
nos dois compiladores e 82 entradas textuais. Sem promover provedor, rebuild
global ou reserva de produtores/observadores/grants do Scheduler. Sete
plataformas/fidelidade, lifecycle, IRQ100k/velocidades/soak globais e
SDK/fontes/notices/CI/distribuição seguem abertos. A meta continua ativa.

R01/R10: [barreira de checkpoint no Scheduler](BARREIRA_CHECKPOINT_SCHEDULER_R10.md)
liga o rollback privado à saída dos temporizadores de estado aceito. Registro
exclusivo na thread dona, token não reutilizado por reset, restauração fora
do mutex e tratamento de exceção/reentrada impedem a próxima chamada do
Scheduler de consumir o estado futuro. Uma restauração falha conserva a
barreira até a dona completá-la. Sem especulação automática no produto.
Passaram 54 cenários reais de CPU/Scheduler GCC/MSVC em três frequências,
com RAM completa, registradores e relógio iguais à referência, solver dirty
e observadores verificados; mais 18 regressões de checkpoint, duas de
retenção do owner e dois mutantes detectados: 76 processos. Quatro fontes
recompilados por compilador, sem rebuild nativo, e 89 entradas textuais.
Ainda faltam a reserva contínua dos produtores/observadores, aceitação de
lotes maiores e medição de ganho. Leitores externos de RAM precisam de
protocolo próprio antes de habilitar o caminho no produto. A mudança de
layout de Scheduler exige recompilar seus consumidores; os clientes desta
campanha foram recompilados, sem alegar rebuild da aplicação inteira.
Sete plataformas/fidelidade, lifecycle, IRQ100k/velocidades/soak globais e
SDK/fontes/notices/CI/distribuição continuam abertos. A meta permanece ativa.

R01/R10: [entradas causais após checkpoint](ENTRADAS_CAUSAIS_CHECKPOINT_R10.md)
verifica produtores enfileirados por outra thread depois de 80 instruções
privadas, com descarte antes da publicação aceita. IRQ externa, escrita de
RAM consumida pelo firmware e observador quiet preservam a ordem na borda;
requestExit durante o checkpoint também converge ao mesmo resultado.
São 18 processos novos GCC/MSVC em três frequências, com traces de 393
registros idênticos byte a byte e RAM completa nas observações e no final,
mais 54 regressões. Nove controles do decodificador detectam ordem, fase e
entrada perdida; não são processos adicionais. Um novo objeto compilado e
três reutilizados por hash por compilador, sem rebuild nativo; 79 entradas
textuais publicadas. O escritor de RAM representa o mecanismo mapeado, sem
alegar teste do periférico DMA completo. Nenhum grant ampliado ou ganho de
throughput demonstrado. Reserva contínua de produtores/observadores e aceite
de lotes, IRQ100k/velocidades/soak globais, sete plataformas/fidelidade,
lifecycle e SDK/fontes/notices/CI/distribuição continuam abertos. Meta ativa.

R01/R10: [fronteira especulativa do Scheduler](FRONTEIRA_ESPECULATIVA_SCHEDULER_R10.md)
acrescenta consulta dona/token, revisão saturante da fila, gerações de
notificações/teto e causas persistentes de invalidação. Inclui quiet no
horizonte e impede que consultas posteriores o ampliem. O cliente causal
exige invalidação após as entradas tardias e usa estado compartilhado para
o rollback sobreviver à saída excepcional do callback. Passaram 78 processos:
dois de fronteira com 16 cenários por compilador, dois de retenção do owner,
18 causais com traces anteriores idênticos, 54 de rollback e dois mutantes
detectados. Scheduler e quatro clientes recompilados por GCC/MSVC; apenas
Session/Service, sem dependência de Scheduler.hpp e com closure conferida,
foram reutilizados. Sem rebuild nativo, um compilador por vez, 91 entradas
textuais. A consulta é observação pontual, não reserva/aceitação atômica ou
cobertura de escritores/leitores externos. Reserva contínua, preempção,
lotes maiores/desempenho, IRQ100k/velocidades/soak globais, sete plataformas
e fidelidade, lifecycle e SDK/fontes/notices/CI/distribuição seguem abertos.
A meta permanece ativa.

R01/R10: [preempção opcional do probe](PREEMPCAO_PROBE_SCHEDULER_R10.md)
liga produtores estrangeiros dos métodos públicos de eventos/timers a um
callback único fora do mutex do Core. Rollback desarma e espera chamadas
emprestadas antes de restaurar. O solicitador fraco de CheckedCpuSession
serializa com close, não retém a CPU e fica inativo após destruição.
Passaram 93 processos GCC/MSVC: dois de fronteira, dois de owner, dois de
coordenação, 18 causais antigos, 12 do perfil de preempção, 54 de rollback
e três mutantes. Seis probes tiveram solicitação dentro do intervalo da
chamada e retorno EXIT parcial, entre 695.092 e 9.856.832 de 64 milhões de
instruções privadas. Replay e traces aceitos ficaram iguais à referência;
isso não é speedup ou benchmark IRQ100k. Build completo de oito unidades
por compilador na base, depois sete objetos reutilizados por closure/flags
e um recompilado por compilador; mutantes GCC separados, um compilador
por vez, sem rebuild nativo. Publicadas 114 entradas textuais. Outros
produtores exigem polling/cancelamento anterior; reserva integral,
aceitação atômica, lotes maiores, IRQ100k/velocidades/soak globais, sete
plataformas/fidelidade, lifecycle e SDK/fontes/notices/CI/distribuição
continuam abertos. A meta segue ativa.

R01/R10: [ticket cooperativo de cancelamento](CANCELAMENTO_COOPERATIVO_PROBE_R10.md)
permite aos produtores marcar parada sem callback nativo nem novo acesso
ao mutex do Core. Ticket publicado sob demanda, leitura atômica independente
do Scheduler, cancelamento persistente em rollback/erro/destruição e emissão
nova recusada depois de tentativa de restauração. Passaram 138 processos:
93 anteriores, dois de ticket com 11 cenários por compilador, 42 nativos
cooperativos e um novo mutante detectado. Nos 36 probes com notificações
sob o mutex, não houve chamada nativa pelo produtor; o progresso observado
após a medição do cancelamento foi de até 1.024 instruções. Replay e traces
ficaram iguais às referências. A v1 parou no código de saída anormal do
controle negativo; a v2 capturou/repassou a exceção da thread e passou.
Nove unidades por compilador recompiladas, um compilador por vez, sem
rebuild nativo; publicadas 160 entradas textuais. Não é reserva integral,
aceitação atômica, grant ampliado ou benchmark de velocidade. Escritores e
observadores reais, lotes maiores/ganho, IRQ100k/velocidades/soak globais,
sete plataformas/fidelidade, lifecycle e SDK/fontes/notices/CI/distribuição
continuam abertos. A meta permanece ativa.


R01/R10: [captura direta e restaura??o seletiva](CAPTURA_DIRETA_CHECKPOINT_R10.md)
preenche o plano no dono nativo e preserva tradu??es de firmware imut?vel
no rollback, com invalida??o por backing/alias e bitmap de c?digo do TCG.
Passaram 285 processos funcionais e 168 janelas pareadas; o provedor v10
completo recompilou 722 unidades sem reutiliza??o de objetos e passou
outros 285 processos. Preservados 205 exports, imports e recursos PE;
12 payloads coincidem com os fontes do produto. Cinco controles de perfil
e dois controles de execu??o detectados. Replay isolado de 16 unidades:
24,94 ?s/bloco, raz?o pareada mediana 4,965; API do Core: 11,54 ?s/bloco,
raz?o 1,730. N?o ? fator IRQ100k nem prova de 3x. O Main foi reconstru?do;
quatro clientes reutilizados por closure/flags e ligados novamente ao
grafo atual. Perfil fechado v10 com 47 payloads, 1.844 entradas textuais
publicadas, no m?ximo dois compiladores; coletor do PC preservado. RAM
ainda copiada integralmente, nenhum grant ampliado habilitado. Pr?ximo:
journal de escrita antes do efeito e coordenador nativo por fronteiras.
IRQ100k/velocidades globais, FPGA/CLP/?udio/gr?ficos, sete plataformas e
fidelidade, lifecycle/soak/RSS e SDK/fontes/notices/CI/distribui??o seguem
abertos. A auditoria e a meta permanecem ativas.


R01/R10: [journal de primeira escrita](JOURNAL_PRIMEIRA_ESCRITA_R10.md)
reserva o backup m?ximo antes da execu??o e copia somente os trechos
atingidos; TCG, helpers, aliases, TLB aquecido/vazio/v?timas e cauda parcial
foram exercitados com or?culo de RAM completa. A primeira vers?o regrediu
pelo rearme de todos os modos de MMU; o rearme no dono nativo percorre
somente modos com tradu??es e eliminou essa regress?o. Campanhas com 330
e 348 processos funcionais, quatro controles negativos cada e 336 janelas
pareadas. Vers?o final: cerca de 10,49 ?s por bloco no Core, raz?o pareada
mediana 1,086 no quantum 16; replay 26,06 ?s, raz?o 1,171. Ganhos isolados,
sem novo resultado IRQ100k ou prova de 3x. Seis variantes recompilaram tr?s
unidades cada, reutilizando 719 por closure/hashes; 205 exports/imports/
recursos preservados. Novo cliente compilado, quatro anteriores reutilizados;
um compilador por vez, sem rebuild completo nem promo??o do provedor.
Publicadas 2.556 entradas textuais em fluxo, sem bin?rios/SDK/telemetria.
A primeira publica??o custosa foi interrompida e preservada; a vers?o final
usa deltas por linhas com reconstru??o exata, sem repetir medi??es.
Pr?ximo: coordenador nativo por fronteiras, reserva/aceite causal e redu??o
das travessias por instru??o. IRQ100k/velocidades globais, FPGA/CLP/?udio/
gr?ficos, sete plataformas/fidelidade, lifecycle/soak/RSS e SDK/fontes/
notices/CI/distribui??o permanecem abertos. Meta ativa.


R01/R10: [sondagem TCG na carga IRQ](SONDAGEM_TCG_IRQ_R10.md) implementou
previs?o por execu??o nativa com fence/permit e restaura??o antes do retorno,
sem ampliar o decoder Thumb. A estrat?gia foi rejeitada por desempenho:
56 janelas pareadas deram 0,153840x em exclusivo/v10 e 0,165637x com journal,
raz?es 0,515/0,559 contra refer?ncias pr?ximas de 0,297x. Servi?o sem
sondagem permaneceu controle. Passaram 16 janelas funcionais com RAM,
17 registradores, contador/clock nos pontos warm/end e MMIO completo;
cada provedor teve 20.018 tentativas diagn?sticas conferidas, com 20.017
checkpoints abertos/restaurados e uma recusa inicial. Dois controles que
previam al?m do primeiro I/O falharam na sincroniza??o esperada. Fontes
privados e receipts publicados em 152 entradas textuais; sem rebuild nativo,
sem promo??o e sem certifica??o ass?ncrona. Compila??o C++ /O2, um compilador
por vez; sem compila??o/profiling/diagn?stico nas janelas medidas; coletor
preservado. Pr?ximo: prefixo retido de uma ?nica execu??o, reserva espec?fica
de participante, handoff causal do Scheduler e frame nativo compacto,
com os gates de observa??o/cancelamento/clock descritos no plano. IRQ100k
3x, velocidades globais, FPGA/CLP/?udio/gr?ficos, sete plataformas/fidelidade,
lifecycle/soak/RSS e SDK/fontes/notices/CI/distribui??o continuam abertos.
Meta integral ativa.


R01/R10: [frame nativo compacto](FRAME_NATIVO_COMPACTO_R10.md) implementou
imagem opaca no dono, c?pia pr?pria MPU, restaura??o seletiva de campos NVIC
e pool TLS de 13.376 bytes, reutilizado pela certifica??o de prefixo. API
save/load p?blico preservada. Passaram 384 processos funcionais, sete
controles negativos e 168 janelas pareadas; FPU/FPSCR, m?scaras/PSP,
HardFault/lockup e cinco se??es p?blicas adicionais foram exercitados.
Diagn?stico conferiu o produtor num?rico ap?s abort; 32 estados opacos
CPU/MPU em c?pias privadas mantiveram o vivo intacto. Omiss?es de FPU/MPU
e corrup??o R7 foram detectadas. Custos isolados, quantum 16: begin/run/
commit 5,03 ?s, raz?o 2,132; Core no instante j? aceito 7,35 ?s, raz?o
1,964. N?o ? IRQ100k 3x. Cinco variantes recompilaram duas unidades sobre
o journal (720 objetos do pai reutilizados), quatro unidades distintas
alteradas contra v10; 205 exports/imports/recursos preservados. Novo cliente
compilado, cinco reutilizados; no m?ximo dois compiladores na prepara??o,
nenhum nas janelas medidas. Publicadas 1.375 entradas textuais sem bin?rios/
SDK/telemetria; sem promo??o, rebuild completo ou aceite de lifecycle.
Pr?ximo: receipt agregado e prefixo retido com ingresso/observa??o causal,
sem sondagem/replay normal. IRQ100k 3x, velocidades globais, FPGA/CLP/?udio/
gr?ficos, sete plataformas/fidelidade, lifecycle/soak/RSS e SDK/fontes/
notices/CI/distribui??o permanecem abertos. Meta integral ativa.


R01/R10: [opera??o agregada de checkpoint](RECIBO_CHECKPOINT_AGREGADO_R10.md)
reduziu begin/run/amostragem a uma passagem no runtime. Falhas p?s-begin
ret?m token/status no recibo e exigem resolu??o expl?cita. Passaram 30
processos funcionais em tr?s frequ?ncias; duas falhas injetadas recuperadas
por abort e um recibo R7 corrompido detectado. Em 42 janelas pareadas contra
chamadas separadas com o mesmo recibo, raz?es 1,486 em commit, 1,520 em
prefixo e 1,215 em abort; tempos agregados 5,32/6,57/16,75 ?s por bloco.
S?o custos locais, n?o IRQ ou integra??o Scheduler. Quatro DLLs privados
recompilaram instance/engine, 720 objetos do pai compacto reutilizados;
205 exports/ordinais/imports/recursos preservados e uma entrada privada
ordinal 206. Cliente novo compilado, quatro reutilizados; um compilador
por vez, nenhum nas janelas; coletor preservado. Publicadas 275 entradas
textuais. Corre??o da ordem de inspe??o de exports verificou outputs
existentes sem repetir medi??es. Sem promo??o ou rebuild completo. Pr?ximo:
reserva espec?fica, handoff causal e prefixo retido. IRQ100k 3x, velocidades
globais, FPGA/CLP/?udio/gr?ficos, sete plataformas/fidelidade, lifecycle/
soak/RSS e SDK/fontes/notices/CI/distribui??o continuam abertos. Meta ativa.


R01/R10: [contabiliza??o m?nima IRQ](IRQ_CONTABILIZACAO_MINIMA_R10.md) retirou
a consulta duplicada de contador no exclusivo com um recibo em uma passagem
nativa, sem previsor/sondagem ou coleta de idle/registradores por instru??o.
Em 28 janelas, candidato exclusivo 0,295923x, raz?o 1,004672; servi?o controle
0,303683x, raz?o 0,993616. Ganho n?o material: candidato isolado n?o promovido.
Oito janelas funcionais tiveram RAM completa, 17 registradores, contador/clock
warm/end e MMIO iguais; diagn?stico conferiu cada contador separado, mutante
foi detectado. Uma unidade nativa por variante, 721 objetos reutilizados;
205 ordinais/imports/recursos preservados e uma entrada privada nova. Main
no mesmo grafo pendente de mem?ria; um compilador por vez, nenhum nas janelas;
coletor preservado. Publicadas 102 entradas textuais. Autoriza??o expl?cita
para remover excesso e aceitar retrabalho registrada; prioridade passa ?
redu??o das passagens completas por instru??o e ao prefixo retido causal.
IRQ100k 3x, velocidades globais, FPGA/CLP/?udio/gr?ficos, sete plataformas/
fidelidade, lifecycle/soak/RSS e SDK/fontes/notices/CI/distribui??o seguem
abertos. Meta integral ativa.

## Resultado futuro retido sem replay

O [resultado nativo retido](RESULTADO_NATIVO_RETIDO_R10.md) passou 45 processos
funcionais e dois controles negativos em três frequências. SEAL devolve a origem
aceita; APPLY instala CPU/RAM/clock guardados sem novo trabalho de instruções.
RAM e snapshot público inteiro coincidem, incluindo FPU e pré-MMIO; alterações
de RAM/código/IRQ/reset/clock recusam a aplicação. O snapshot completo encontrou
e permitiu corrigir o syndrome temporário de MMIO ainda não retirado, somente
no prefixo certificado. A publicação verifica bytes binários sem conversão Windows.
Três unidades nativas por variante, 719 reutilizadas, 205 exports preservados e
uma entrada privada nova; um cliente compilado e quatro reutilizados.
Ainda há cópia integral dos backings, alocações e flush global; sem medição IRQ,
integração Scheduler ou promoção. Próximo: handoff causal no Core, recuperação
antes de entradas antecipadas e deltas/pool. Meta integral e IRQ100k 3x abertos.


## Retenção combinada: resultado integrado e mudança de direção

A [retenção combinada na IRQ](IRQ_RETENCAO_COMBINADA_R10.md) foi medida no Core:
84 janelas pareadas somadas entre três candidatos, com RAM/17 registradores/
clock/MMIO iguais. Flush global: 0,008603x; invalidação seletiva: 0,009767x;
mais pool: 0,050450x, razão pareada 0,171524 contra stepping no mesmo grafo/
provedor. Serviço controle permaneceu aproximadamente 0,30x. Nenhum candidato
promovido; o caminho de produção continua preservado e 3x não foi atingido.
Duas campanhas nativas passaram 51 processos funcionais e três controles
negativos cada; SMC por alias detecta omissão da invalidação. Pool libera em
RELEASE. Perfil separado, sem uso como throughput, mostrou 88,5% das fases
instrumentadas em captura/cópia/conferência integral; abort médio 15,14 µs.
A próxima arquitetura deve combinar CPU/RAM privadas vivas, publicação de deltas,
reserva causal por participante e operação agregada. Rollback fica para
cancelamentos, não para cada bloco normal. A hipótese de flush global dominante
foi enfraquecida pelo A/B; não seguir atribuindo a ele toda a regressão.
Recuperação antecipada, DMA/observadores dinâmicos, velocidades globais, sete
plataformas/fidelidade, lifecycle/soak/RSS e distribuição permanecem abertos.
Meta integral ativa.


## Executor vivo: composição medida com duas áreas de memória

O [executor privado vivo](EXECUTOR_PRIVADO_VIVO_R10.md) combina frame compacto,
journal, backings privados, publicação esparsa, chamada agregada, fronteiras e
rastreamento persistente. CPU/RAM futuras permanecem vivas; commit não aborta,
restaura CPU ou repete instruções. IRQ100k final: 0,332550x, razão pareada 1,142436
contra stepping; serviço controle 0,299647x, razão 0,980256. Mais 28 janelas
diretas com/sem contador agregado não provaram vantagem adicional dessa peça.
getenv por contabilização causou perda numa combinação intermediária; foi
substituído por opção armazenada na vinculação. Variantes foram preservadas.

Passaram 48 processos funcionais com snapshots públicos inteiros, três controles
nativos, 100 inicializações finais, quatro processos IRQ diagnósticos e controle
de contador corrompido no Core. A recusa intermitente pré-MMIO foi localizada em
Object.ref do NVIC; só esses quatro bytes são normalizados numa cópia. Autoteste
altera todos os 4.864 bytes e exige recusa para todo o restante. Duas campanhas
finais somam 56 janelas medidas. Quatro unidades nativas por variante, 718 objetos
reutilizados, 205 exports preservados e uma entrada privada. 604 entradas textuais
arquivadas; sem promoção, telemetria ou cópia integral do corpo externo cputlb.c.

Próximo: reserva causal por participante e versões dos backings reais, ingresso/
DMA/observação antecipados, recuperação antes da mutação e combinação com o dono
dos periféricos. Circuito estático não certifica produtores desconhecidos.
1x/3x, fatores globais, sete plataformas/fidelidade, lifecycle/soak/RSS e
SDK/fontes/notices/CI/distribuição continuam abertos. Meta integral ativa.


## Recuperação anterior ao ingresso validada no Scheduler

A [recuperação de prefixo](RECUPERACAO_INGRESSO_R10.md) materializa o trabalho
anterior antes de admitir IRQ, escrita por alias estilo DMA ou observação.
A entrada é inserida depois da execução privada; o limite exclui todo o ns
empatado do Core. Write sincroniza os dois backings/aliases e invalida código;
mutações avançam revisão uma vez. API viva v1 preservada; export privado 207 novo.

Passaram 72 processos diferenciais no Scheduler real (3 frequências, 3 entradas,
4 posições, baseline/candidato), dois controles negativos e 48 processos de
regressão v1, com RAM/17 registradores/clock/snapshot inteiro em quatro fronteiras.
Foram preservadas e corrigidas duas tentativas: consulta de tamanho do snapshot
e entrada de instância IRQ sob BQL já adquirido. Quatro unidades nativas por
variante, 718 reutilizadas; um cliente novo e cinco reutilizados. Pacote de 473
entradas textuais. Sem benchmark ou promoção; 0,333x anterior não é nova medição.

Próximo: vincular reserva/versões ao runtime e memória gerenciada reais, ingressos
DMA/comandos/debug/observadores e recuperação automática antes da mutação.
O fixture fechado não certifica lease assíncrona ou controlador DMA completo.
IRQ100k 3x, velocidades globais, sete plataformas/fidelidade, lifecycle/soak/RSS
e fontes/SDK/notices/CI/distribuição permanecem abertos. Meta integral ativa.


## Handoff pré-evento no Scheduler do produto

O [hook pré-evento](HANDOFF_PRE_EVENTO_R10.md) executa recuperação fora do mutex
do Core antes da ação, incluindo quiet e evento de componente sem callback.
A identidade do Timer preserva a própria conclusão settled. Hook instalado exige
cobertura OtherInput e revoga a declaração antiga; não concede lease ao solver.

Main reconstruído; passaram quatro cenários GCC com controle negativo, sete
CTests MSVC e 72 processos diferenciais TCG com recuperação automática. Os
produtores não chamam recover. Controle nativo com apenas a chamada Scheduler
omitida recusa o input antes de agir; continuam os dois controles de replay/sync.
Recuperação conserva trabalho bruto. Clientes cost/ingress recompilados, quatro
reutilizados; provedor anterior íntegro, sem recompilação. Pacote com 289 entradas.
Sem benchmark: 0,333x anterior não foi medido novamente.

Registro/composição no runtime, backings gerenciados e produtores/observadores
reais continuam pendentes. Exceção impede a ação, mas não repete o evento retirado
nem limpa token nativo automaticamente. Solver, comandos fora da fila, debug,
reset/coortes e lease assíncrona exigem integração própria. IRQ100k 3x, fatores
globais, sete plataformas/fidelidade, lifecycle/soak/RSS e distribuição permanecem
abertos. Meta integral ativa.

R68: profiling da IRQ100k F411 contou 50.000 staged writes no trecho medido;
nenhuma compartilhou timestamp. No acumulado do aquecimento e trecho medido,
60.006 commits produziram 60.006 grupos. Coalescencia por timestamp nao reduz
callbacks nesta carga. R67 tambem nao encontrou timer enfileirado a ate 1.000 ns
das escritas; nao ha fusao local sustentada por esses dados. O fator 0,472x
observado tinha profiling habilitado e nao vale como throughput de produto.
Teste `scheduler_input_domain` passou; instrumentacao e log estao em
[R68](execucao/r68-staged-timestamp-groups/README.md). A meta arquitetural
continua ativa; o proximo ganho precisa atuar no custo por evento ou na
fronteira causal mais ampla, preservando ordem/timestamps aceitos.

R69: callbacks do MCU agora carregam origem sem marcar o componente dirty; o
teste `scheduler_input_domain` passou no MSVC Release. Na IRQ100k, o perfil
contou 60.008 fronteiras callback e zero com origem atribuída, apesar de 60.006
commits staged do componente 0. A igualdade das contagens R60/R68 nao prova
que esses commits criavam as fronteiras. A causa precisa ser localizada entre
os demais callbacks ou sua ordem na fila antes de remover eventos. O run
diagnostico marcou 0,471x com profiling e nao e throughput de produto.
Evidencia e limites em [R69](execucao/r69-event-source-attribution/README.md).

R70: a fila agora informa qual API originou a próxima fronteira callback. Na IRQ100k F411, as 50.001 callbacks medidas passaram por `scheduleAt` genérico; nenhuma veio das rotas em janela, evento, unlocked ou atribuída ao componente. Isso ainda não identifica o chamador nem prova relação temporal com os staged writes. Os sete testes do Scheduler passaram em MSVC Release. O último fator, 0,463x, é profiling diagnóstico, não throughput. Evidência e limites em [R70](execucao/r70-callback-origin/README.md).
