# 85. LQEMU: registro das etapas (desde 2026-12-17)

## Etapas 4/8: retirada das propriedades de classe QOM (22/12/2026)

**[C]** `--retire-qom-properties` integra a retirada ao close real, após
o encerramento das instâncias. Primeiro valida a posse de todos os
payloads. Dados desconhecidos recusam o fechamento e preservam o destino.
Depois fecha a admissão, retira as tabelas das classes, retorna suas
referências GLib e libera somente os wrappers registrados como próprios.
Os registros de posse também são liberados. O recibo imutável conserva
os totais anteriores e os descartes; repetir o close preserva o resultado.

**[C/M]** A classificação de dados emprestados ocorre nas fábricas de
origem, por identidade da propriedade, permitindo payloads compartilhados.
Abrange as definições qdev/legacy, ponteiros uint8/16/32/64 e descritores
estáticos de parâmetros. O primeiro ensaio em execução revelou **25**
destes últimos: **19** de throttle-group, **3** de iothread e **3** de
event-loop-base. São estruturas estáticas que descrevem parâmetros e
seus offsets. Esse ensaio recusado é preservado como descoberta; a
classificação foi adicionada aos três caminhos de origem.

**[M]** No perfil com a classe abstrata de prova, são retornadas as
referências de **338 tabelas**, com liberação observada de **223 objetos
de propriedade**, **80 wrappers próprios** e um valor padrão QObject.
Os **126 payloads emprestados** permanecem preservados, incluindo duas
propriedades que compartilham o mesmo dado. Os campos `class->properties`
ficam nulos. A fixture observa chamadas reais de liberação e confirma
zero chamadas ao callback destinado à liberação de dados de instâncias.

**[C/M]** A operação exige dono original, BQL, instâncias encerradas e
quiescência de leitores/mutações de tipos, classes e propriedades. Uma
visita ativa impede o descarte. O contrato exige devolver referências
extras das tabelas e encerrar os usos de propriedades/iteradores antes
do close. Busca, adição, uso de iterador antigo e inicialização de classe
tardios encontram a admissão encerrada antes de acessar as tabelas
retiradas. Consultas diagnósticas posteriores usam o recibo ou recusam a
visita, conforme a API.

**[M] Evidência:** `2026-12-22-arm-qom-properties-campaign.json` e seu
`-evidence.zip`, em `engine/integration/qemu-static/results`, auditam
**114 casos**: 72 com retirada integrada, 24 da base de inventário e
18 detecções negativas. As 11 falhas de realização são cobertas nos dois
relógios, no chamador comum/já em fibra e na árvore profunda. Os nove
controles exercitam dados desconhecidos, visitante ativo, retenção de
tabelas/wrappers, tentativa de liberar dado emprestado e quatro acessos
tardios. O positivo principal congela **904 entradas**, recompila **19
unidades** com `-Werror` e liga **459 objetos explícitos**. A auditoria
confere fontes, dependências, objetos, arquivos estáticos/membros thin,
executáveis e logs; mantém **250/312/812/875 ns** nos acessos MMIO e zero
execução guest nas falhas. Provedor e cinco artefatos protegidos seguem
inalterados. Campanhas independentes executam em paralelo; cada matriz
reutiliza seu build em 24 processos. O Git recebe fontes próprias e
evidência textual compactada, sem novos executáveis ou DLLs.

**Limites:** classes, descritores de tipos, interfaces e alocações
específicas de cada classe continuam vivos. Seus acessos/caches, demais
registros globais, adoção na DLL pública e reinício/unload permanecem
pendentes. Este avanço não conclui as etapas 0–11 nem altera os fatores
de velocidade e os timestamps virtuais exigidos pelo plano.

## Etapas 4/8: posse dos descritores e propriedades de classe QOM (22/12/2026)

**[C]** O modo privado `--inventory-qom-types` integra o inventário ao
encerramento real, depois de fechar o domínio de instâncias. Acompanha
todo `type_new`, incluindo descritores de interfaces sintéticas que não
entram no índice público. Valida identidades únicas, pertencimento de
pais/classes/interfaces e tabelas de propriedades independentes, sem
inicializar classes adicionais durante a visita.

**[C]** As fábricas de propriedades de classe string, bool, enum, tm e
link registram a posse de seus wrappers alocados. O inventário exige
que cada alocação esteja ligada exatamente a uma propriedade de sua
classe. Registro duplicado é recusado. Um `opaque` sem registro continua
sem classificação; sua presença não autoriza `g_free` nem a chamada de
um callback destinado a instâncias. Ponteiros e dados estáticos usados
pelas propriedades precisam conservar sua vida própria.

**[M]** Com a classe abstrata de prova, sem criar sua instância, o perfil
contém **171 tipos indexados, 339 descritores e 168 interfaces sintéticas**;
**338 classes inicializadas, 222 propriedades, 80 wrappers próprios e
125 payloads sem classificação**. A prova inclui as cinco fábricas e um
ponteiro emprestado que permanece intacto. O inventário exige BQL, dono
original e instâncias encerradas; recusa antecipada/thread incorreta
preserva o destino. O chamador também deve ter parado leitores e
mutações de tipos/classes; callbacks de visita são somente de leitura.

**[M] Evidência:** `2026-12-22-arm-qom-types-campaign.json` e seu
`-evidence.zip`, em `engine/integration/qemu-static/results`, auditam
**100 casos**: 72 com inventário integrado, 24 da base de regressão e
quatro detecções negativas. As 11 falhas de realização passam nos dois
relógios, no chamador comum/já em fibra e na árvore profunda. Os controles
detectam tanto a omissão de um wrapper próprio quanto registro duplicado.
O positivo principal congela **877 entradas**, recompila **15 unidades**
com `-Werror` e liga **459 objetos explícitos**; os arquivos estáticos e
membros thin também são vinculados por hash. A auditoria confere fontes,
dependências, objetos, executáveis e logs. Mantém os timestamps MMIO de
**250/312/812/875 ns**; as falhas não executam guest. A DLL aceita e os
cinco artefatos protegidos permanecem inalterados. Cada matriz reutiliza
seu build em 24 processos; campanhas independentes rodam em paralelo.
Falhas de desenvolvimento ficam identificadas como experimentos sem
aceite. O pacote Git contém evidência textual, sem novos binários nativos.

**Limites:** este passo identifica posse e dependências, mas ainda não
destrói classes, descritores ou a tabela de tipos. Aposentadoria de seus
acessos/caches, alocações específicas de cada classe, outros registros
globais, promoção da DLL pública e reinício/unload continuam pendentes.
As etapas 0–11 permanecem em andamento. Este trabalho não altera a
vazão medida nem o requisito de tempo virtual comum a MCU, FPGA, CLP e
gráficos, com fatores de 1,00x a 3,00x e modo Livre.

## Etapas 4/8: domínio completo de instâncias QOM e sentinela de physmem (22/12/2026)

**[C]** `--seal-qom-instances` acompanha os caminhos centrais de criação,
inicialização e finalização do QOM, incluindo objetos sem pai e armazenamento
embutido. O registro guarda identidades e nomes de tipo, sem assumir
referências dos objetos. A vida registrada começa antes da inicialização;
na finalização, a identidade sai do mapa ativo e permanece contabilizada
como `retiring` até retornar o callback de liberação. Um token separado
permite reutilização do endereço por outra instância sem confundir as vidas.

**[C]** Operações em andamento também têm admissão atômica. O fechamento
exige zero instâncias vivas, zero finalizações pendentes, totais de criação
e descarte iguais e nenhuma outra operação. Só então fecha a admissão,
libera o mapa e encerra o mutex. Consultas posteriores usam o recibo
imutável; novas criações/inicializações são recusadas antes de acessar o
mutex encerrado. Visitas diagnósticas não dereferenciam os objetos e
mantêm sua operação reservada enquanto usam o snapshot. Isso ainda não
fecha a tabela de tipos nem suas outras formas de acesso.

**[M/C]** O primeiro ensaio detectou uma instância real fora das árvores:
`io_mem_unassigned`, região estática anônima de physmem. Sua retirada agora
exige espaços/vistas/CPU já encerrados, identidade e ops nativos esperados,
referência única, ausência de pai/alias/RAM/eventos e listas vazias. Retorna
a referência QOM e limpa o armazenamento estático; não o passa a `g_free`.
O ensaio anterior fica preservado como descoberta, sem aceite.

**[M]** A fixture mantém um pin nessa região e um contêiner órfão. Depois,
finaliza o órfão em outra thread e bloqueia seu callback antes de liberar
o armazenamento. O close permanece retomável nos três pontos; confirma
também que uma recusa não fecha a admissão de outras instâncias. Somente
após a liberação real, o retorno do finalizador e o join da thread o
registro encerra. Repetição, thread incorreta e tentativas tardias de
`object_new`/`object_initialize` são verificadas. No caso normal mínimo,
**174 instâncias criadas/finalizadas**; no perfil profundo, **303**.

**[M] Evidência:** `2026-12-22-arm-qom-instances-campaign.json` e seu
`-evidence.zip` auditam **106 casos**: 24 da base QOM, **72 encerramentos
do domínio de instâncias** (66 após falhas de realização) e dez detecções
negativas. As 11 falhas passam nos dois relógios, com chamador comum/já em
fibra e numa matriz profunda. O positivo congela **874 entradas**,
recompila **15 unidades** com `-Werror` e liga **459 objetos explícitos**,
além dos arquivos estáticos/membros thin vinculados por hash. Os casos
com execução mantêm **250/312/812/875 ns**; as falhas não executam guest.
A DLL aceita, seus objetos base e os cinco artefatos protegidos não mudaram.
Cada matriz reutiliza a compilação em 24 processos independentes.

**Limites:** composição privada. O resultado prova o encerramento das
vidas observadas pelos caminhos instrumentados, não a liberação de toda
alocação QEMU/GLib. Tabela de tipos, acessos e registros globais restantes,
promoção da DLL pública, falhas fora da matriz, recriação/unload e auditoria
de licenças continuam pendentes. Não há medição nova de throughput.

## Etapas 4/8: raízes QOM pública e interna no close integrado (22/12/2026)

**[C]** `--retire-qom-roots` acrescenta ao close a retirada dos caches e
das árvores QOM pública/interna, depois de máquina e reset. A composição
substitui os dois accessors nativos; diagnósticos apenas consultam os
ponteiros existentes, sem instanciar uma raiz ausente. Os getters recusam
uso após o fechamento terminal, em vez de recriar contêineres.

**[C]** O preflight confere as duas árvores antes de qualquer mutação:
contêineres da classe exata, referência única, parentesco consistente,
ausência de aliases e apenas propriedades de filho com os callbacks nativos
esperados. Tipo, propriedade ou referência inesperados recusam a operação
inteira, preservando saída e caches. Metadados auxiliares acompanham os nós
sem assumir posse. Após validar tudo, os caches são limpos e os nós são
retirados em ordem inversa, filhos antes dos pais, evitando finalização
recursiva da árvore. A tabela de tipos permanece intacta.

**[M]** A fixture profunda cria uma cadeia de **128 níveis**, exercita pins
em três objetos e confirma **130 liberações**. Os testes com raiz interna
opcional e com árvore apenas pública cobrem ambos os caches. O perfil
`--qom-native-tree` não acrescenta essa árvore e confirma a retirada da
**única raiz pública** remanescente do bootstrap privado, sem instanciar a
raiz interna. Cada recusa confirma que nenhum nó monitorado foi liberado;
thread incorreta, objeto não contêiner, propriedade booleana extra,
repetição e getters tardios também são verificados.

**[M]** Os probes de tipo/propriedade são instalados em sequência, depois
de devolver os pins, para que um bloqueio não esconda outro. O primeiro
controle de pin expôs essa lacuna na fixture anterior, corrigida sem
enfraquecer o preflight. O controle antigo não detectado e o build mínimo
com aviso de laço constante ficam preservados sem aceite.

**[M] Evidência:** `2026-12-22-arm-qom-roots-campaign.json` e seu
`-evidence.zip` auditam **112 casos**: 24 da base integrada, **74 retiradas
QOM** (66 após falhas de realização) e 14 detecções negativas. As 11 falhas
passam nos dois relógios; a árvore profunda cobre os dois estados do
chamador e uma matriz adicional cobre a árvore nativa mínima. As matrizes
reutilizam cada compilação em 24 processos novos.
O positivo congela **869 entradas**, recompila **15 unidades** com
`-Werror` e liga **459 objetos explícitos**, além dos arquivos estáticos
vinculados por hash. O mapa confere a substituição real da unidade QOM.
DLL, objetos base e cinco artefatos protegidos continuam iguais; os
timestamps MMIO permanecem **250/312/812/875 ns**.

**Limites:** composição privada e retirada somente das árvores qualificadas
pelo preflight. Isso não prova ausência de objetos fora dessas árvores.
Tabela de tipos, outros registros/raízes QOM/GLib, promoção da DLL pública,
falhas de inicialização fora da matriz, recriação/unload e auditoria de
licenças continuam pendentes. Não há nova medição de throughput sustentado.

## Etapas 4/8: raízes liberadas nas 11 falhas de realização (22/12/2026)

**[C]** O close integrado agora usa a mesma sequência retomável para
bootstrap bem-sucedido e para os 11 pontos de falha de realização já
injetados pelo ensaio. O `start` continua devolvendo o erro original; o
close preserva o handle enquanto há pins e só o limpa após retirar também
as raízes globais. Isso substitui o aceite anterior limitado a preservar
o fechamento antigo dos casos 1 e 11 sem liberar essas raízes.

**[C]** Na parada sem CPU, a limpeza de I/O já marca o runtime como
fechando. O preflight agora aceita essa origem somente com recibos do
estado nativo: fase vazia concluída, nenhuma CPU/fibra iniciada e flags
reais de I/O sincronizado; RCU ainda precisa aceitar retiradas. As consultas
são compostas nas unidades RR e RCU efetivamente ligadas. Uma primeira
retirada após o encerramento de RCU continua recusada, sem alterar a saída,
mesmo quando o recibo de I/O vazio está presente. Retomadas de uma retirada
já concluída permanecem idempotentes.

**[M]** A matriz cobre os seguintes pontos, sempre com guest zero nos erros:

| Etapa | Falha injetada |
| --- | --- |
| 1 | Antes da realização do sistema ARMv7M |
| 2 | Tipo de CPU indisponível |
| 3 | Propriedade da CPU recusada |
| 4 | Quantidade de regiões MPU inválida |
| 5 | Quantidade de vetores NVIC inválida |
| 6/7 | Antes/depois da realização de SysTick |
| 8/9 | Antes/depois da realização de DWT |
| 10 | Depois da realização do sistema ARMv7M |
| 11 | Depois da criação de AS/vCPU da CPU |

**[M]** Cada caso confirma dez liberações monitoradas, devolução dos cinco
pins por fase, liberação do array de reset, registro de vistas vazio e
fechado, um pedido de shutdown e um join real de I/O. Os dois relógios e
os dois estados do chamador (thread comum/já em fibra) passaram. A fixture
foi corrigida para desarmar cada observação de identidade na primeira
liberação: endereços reutilizados pelo allocator não contam como novas
liberações do objeto anterior. Os ensaios preliminares e o diagnóstico
dessa contagem ficam separados do aceite.

**[C/M] Aceleração da validação:** `--failure-matrix` compila cada perfil
uma vez e executa os estágios 0–11 nos dois relógios: **24 execuções por
compilação**. Cada execução usa um processo novo, sem sugerir que recriação
ou unload tenham sido resolvidos. O fechamento também vincula por hash os
arquivos estáticos explícitos, os membros externos de arquivos thin e as
listas de símbolos. O mapa confirma a unidade RCU composta, sem selecionar
o membro RCU original do arquivo estático.

**[M] Evidência:** `2026-12-22-arm-failed-roots-campaign.json` e o
`-evidence.zip` auditam **58 casos**: dois da base anterior, quatro sucessos
integrados, **44 encerramentos com falha de bootstrap** e oito detecções
negativas. O positivo congela **849 entradas**, recompila **14 unidades**
com `-Werror` e liga **459 objetos explícitos no response**, com **468
vínculos adicionais de arquivos de link** conferidos. Timestamps dos casos
com execução seguem **250/312/812/875 ns**; os erros não executam guest/MMIO.
A DLL aceita, seus objetos base e os cinco artefatos protegidos permanecem
iguais.

**Limites:** composição privada; a promoção da DLL pública, outras
raízes/tipos QOM/GLib, falhas de inicialização fora desses pontos,
recriação/unload e a auditoria de licenças seguem pendentes. Os resultados
verificam lifecycle e interoperabilidade; não medem throughput sustentado
nas velocidades configuradas ou no modo Livre.

## Etapas 4/8: raízes integradas ao close retomável do runtime (22/12/2026)

**[C]** O perfil `--integrate-roots` leva a sequência de retirada para
`lq_tcg_arm_runtime_close()`, por composição do próprio runtime. O novo
`runtime_roots.c` retira os espaços/vistas antes do shutdown de RCU/TCG e,
após confirmar o shutdown e fazer join da thread de I/O, libera regiões,
máquina/barramento/acelerador e raiz de reset. Esse caminho não chama
`machine_space_before/after` nem outros hooks de fixture.

**[C]** O estado de cada runtime conserva os recibos de shutdown e join,
além do progresso das raízes. Se uma referência externa bloquear uma fase
posterior, o close mantém o handle para nova tentativa. A retomada não
reenviará um semáforo para a thread já encerrada nem repetirá seu join.
Imagem, semáforos e restauração da fibra do chamador ficam para o sucesso
final, depois da retirada das raízes. O accessor de progresso é privado,
somente leitura e exige BQL/thread original.

**[M]** A fixture mantém cinco pins reais, devolvidos por fase: vista de
I/O, região global, máquina, raiz de reset e callback de ROM. A sequência
retoma inclusive depois do join da thread de I/O. Confirma dez frees
globais, a chamada real de liberação do array, um único pedido de shutdown
e um único join de I/O observado no wrapper nativo. Confere também o caso
em que o chamador já era uma fibra, preservando/restaurando seu estado.
As fases aceitas não são dirigidas pela fixture; ela apenas mantém/devolve
referências e observa os resultados do close.

**[M]** Falhas de bootstrap 1 e 11 continuam usando o fechamento anterior,
com CPU/graph/contextos liberados e handle limpo. Essa compatibilidade não
aceita a retirada das raízes globais de bootstrap parcial. A integração
preserva explicitamente esse caminho e não amplia seu contrato.

**[M] Evidência:** `2026-12-22-arm-integrated-roots-campaign.json` e seu
`-evidence.zip` auditam **16 casos** nos relógios legado e racional: dois
casos da retirada anterior, quatro closes integrados (chamador comum e já
em fibra), quatro compatibilidades de falha e seis detecções de controles
negativos. Omitir o preparo dos espaços, omitir a retirada final ou tentar
reenviar shutdown após o join é detectado sem aceitar timeout como sucesso.
O positivo congela **833 entradas**, liga **458 objetos** e recompila
**12 unidades** com `-Werror`. O primeiro build de fixture que falhou fica
retido sem aceite. Os timestamps MMIO seguem **250/312/812/875 ns**; a DLL
aceita, seus objetos base e os cinco artefatos protegidos permanecem iguais.
As campanhas independentes rodam em dois processos em paralelo.

**Limites:** a composição usa objetos nativos reais, mas a DLL pública
aceita permanece inalterada. Sua promoção, as demais raízes/tipos QOM/GLib,
o encerramento global de bootstrap parcial, recriação/unload e a auditoria
de licenças continuam pendentes. O teste verifica lifecycle e timestamps;
não mede throughput sustentado nas velocidades configuradas/modo Livre.

## Etapas 4/8: coleção própria de reset e retirada da raiz global (22/12/2026)

**[C]** `reset-container-owned.c` substitui a pequena unidade nativa da
coleção de reset na composição experimental. Preserva a interface Resettable,
ordem de visita e referências emprestadas, mas agora libera o array na
finalização. A raiz global tem accessor terminal próprio: seu fechamento
limpa o ponteiro e impede que um reset tardio recrie o singleton.

**[M]** O primeiro ensaio de execução encontrou uma inscrição restante após
liberar a máquina. A inspeção identificou o callback nativo `rom_reset`,
registrado mesmo com a lista de imagens vazia. Ele não é descartado como um
handler desconhecido: a composição de loader confere identidade, inscrição
única, lista de ROMs vazia, ausência de firmware configurado, referência QOM
única, ausência de filhos e estado de reset inativo antes de autorizar sua
remoção. ROMs carregadas ou configuração de firmware continuam fora desse
caminho de retirada. O bloqueio descoberto e os builds preliminares ficam
preservados sem aceite de execução.

**[C]** `--retire-reset-root` inclui o shutdown anterior e a retirada da
máquina. Só então o novo preflight permite liberar a raiz e o objeto do
callback de ROM. Exige BQL/thread original, referências únicas, nenhuma
inscrição adicional, filho QOM ou reset ativo. Recusas mantêm saída e estado.
A coleção não assume posse dos objetos registrados. A liberação do array
usa a função real da GLib; o ensaio intercepta essa chamada e confirma
separadamente os dois frees QOM pelo allocator.

**[M]** A fixture verifica propagação recursiva de reset, preservação das
referências emprestadas e ordem real dos handlers legados: **1/2/1** antes
de remover uma duplicata e **1/2** depois. A busca nativa remove a última
correspondência de função/opaque. Também testa pins na raiz e no callback,
reset ativo em cada um, filhos inesperados, thread incorreta, ausência de
BQL, repetição idempotente e recusa de reset depois do fechamento terminal.

**[M] Evidência:** `2026-12-22-arm-reset-root-campaign.json` e seu
`-evidence.zip` auditam **20 casos** nos relógios legado e racional: duas
observações, quatro retiradas corretas (máquina e máquina/raiz de reset) e
14 detecções de controles negativos. Eles omitem os gates de referência da
raiz/callback ou de handlers adicionais, a liberação do array, da raiz ou do
callback, além de tentar um reset após o fechamento. O positivo congela
**829 entradas**, liga **457 objetos** e recompila **11 unidades** com
`-Werror`. Os timestamps MMIO permanecem **250/312/812/875 ns**; DLL, objetos
base e cinco artefatos protegidos continuam iguais. A matriz usa dois
processos independentes em paralelo. Os ensaios que falharam e a descoberta
do handler de ROM ficam separados dos casos aceitos.

**Limites:** ainda é uma composição privada do bootstrap bem-sucedido,
sem promover a DLL pública nem encerrar a auditoria de licenças. Outras
raízes QOM/GLib, tabela de tipos, registros globais restantes, bootstrap
parcial, adoção pública e recriação/unload seguem pendentes. O avanço não
constitui medição de throughput nas velocidades configuradas ou no modo Livre.

## Etapas 4/8: retirada terminal da máquina, barramento e acelerador (22/12/2026)

**[C]** O probe privado inclui `--retire-machine`, que exige a conclusão real
do shutdown de RCU/TCG e a liberação anterior das regiões globais. Uma marca
atômica na composição de `runtime_shutdown.c` confirma que código e contextos
foram liberados; ela não altera o fonte fixado pela DLL aceita. O preflight
confere a máquina privada exata, três contêineres conhecidos, barramento
padrão vazio e acelerador TCG, incluindo referências QOM, parentesco,
ausência de filhos extras e estado de reset. Toda recusa preserva saída e
objetos. A thread proprietária original e BQL continuam obrigatórios.

**[C]** Dois vínculos sem posse QOM também são tratados: o registro de reset
do barramento e o cache de `qdev_get_machine()`. O primeiro é contado na
coleção nativa e removido antes de liberar o barramento; o segundo é limpo
antes de liberar a máquina. Os getters de máquina e barramento recusam uso
posterior ao fechamento terminal, impedindo recriação acidental. O caminho
especial de `bus_unparent` aceita somente o barramento padrão durante o
commit previamente validado, mantendo a asserção nativa nos demais casos.

**[M]** A fixture confirma seis frees: máquina, três contêineres, barramento
e acelerador. `/machine` deixa a raiz QOM; `current_machine`, o ponteiro do
barramento e o cache ficam vazios. Confere pins em cada um dos seis objetos,
filhos inesperados em quatro pontos da árvore, registro de reset duplicado,
reset ativo, thread incorreta e ausência de BQL. Após a liberação, executa
um reset global real e repete a operação terminal sem nova liberação.

**[M] Evidência:** `2026-12-22-arm-terminal-machine-campaign.json` e o
`-evidence.zip` auditam **34 casos** nos relógios legado e racional: duas
observações, seis retiradas corretas (espaços, regiões e máquina) e 26
detecções de controles negativos. Os novos controles omitem a proteção de
referência da máquina, a remoção do reset ou a limpeza do cache; outro
restaura a asserção nativa de vida permanente do barramento. Duas sondagens
adicionais confirmam a recusa dos getters após a retirada. O positivo congela
**804 entradas**, liga **457 objetos** e recompila **nove unidades** com
`-Werror`, reutilizando o restante. Os dois builds preliminares que falharam
por inclusões ausentes são preservados sem aceite de execução. DLL, objetos
base e cinco artefatos protegidos permanecem iguais; os timestamps MMIO
continuam em **250/312/812/875 ns**. A matriz executa dois processos de teste
independentes em paralelo; isso reduz a espera sem constituir medição de
throughput do simulador.

**Limites:** composição experimental do bootstrap privado bem-sucedido,
sem promoção da DLL pública. Raízes QOM/GLib, tabela de tipos, registros
globais restantes, falhas parciais de bootstrap, recriação/unload, adoção
pública e auditoria de licenças seguem pendentes. Liberar esses seis objetos
não prova o encerramento de todo o processo nem throughput sustentado nas
velocidades configuradas.

## Etapas 4/8: liberação das regiões globais de memória e I/O (22/12/2026)

**[C]** A composição experimental agora finaliza os dois objetos QOM das
regiões globais e libera seus buffers, alocados pelo bootstrap. A operação
exige BQL, a thread proprietária original e o encerramento completo de todas
as vistas. Antes de alterar qualquer objeto, confere as duas regiões: posse
pelo contêiner esperado, referência QOM única e ausência de sub-regiões,
aliases, RAM, eventos e intervalos de coalescência. Uma referência externa
em qualquer região recusa a operação inteira, preservando saída e estado.
Os ponteiros globais são limpos antes da liberação do armazenamento.

**[M]** O ensaio executa a liberação depois da parada real do runtime. Confere
os dois frees no allocator, ponteiros nulos, repetição idempotente e registro
de vistas ainda fechado e vazio. Também verifica recusa durante execução,
sem BQL, em outra thread e com pin QOM em cada uma das regiões. A composição
preserva as modificações de physmem usadas pelo espaço de endereços da CPU.

**[M] Evidência:** `2026-12-22-arm-global-regions-campaign.json` e seu
`-evidence.zip` registram a matriz nos relógios legado e racional: **20 casos**,
com duas observações, quatro retiradas corretas (espaços e espaços/regiões) e
14 detecções de controles negativos. Os novos controles omitem o gate de
referência QOM ou os frees do armazenamento. O positivo congela **767 entradas**,
liga **457 objetos** e recompila somente quatro unidades com `-Werror`.
As **29 vistas criadas/destruídas** e os timestamps MMIO **250/312/812/875 ns**
permanecem iguais. A árvore observada passa de sete para cinco objetos,
mantendo máquina, três contêineres e barramento. DLL, objetos base e cinco
artefatos protegidos seguem inalterados.

**Limites:** ainda é uma composição privada de teste, sem alteração da DLL
provedora. Máquina, três contêineres, barramento padrão, acelerador e tipos
QOM continuam alocados. O barramento possui uma premissa nativa de vida
permanente que precisa ser tratada antes de liberar a máquina. Bootstrap
parcial, adoção pública, recriação/unload e auditoria de licenças continuam
pendentes. As velocidades configuradas e o modo Livre seguem sendo requisitos
globais do simulador; este avanço de lifecycle não mede throughput sustentado.

## Etapas 4/8: posse de vistas históricas no encerramento (22/12/2026)

**[C]** `memory-live-views.inc` registra cada FlatView construída e retirada
pelo motor de memória, incluindo versões que já saíram do cache e do mapa
atual. Os hooks são compostos nas duas funções de ciclo de vida do motor
aceito, sem alterar o layout de FlatView. Uma lista própria protegida por
mutex acompanha identidade e posse; cada nó é liberado na retirada real.
O diagnóstico exige BQL. Ao concluir, não restam entradas, os totais de
criação/destruição coincidem e o mutex é encerrado. Novas construções após
esse fechamento terminal são recusadas por erro de contrato.

O preflight dos espaços globais agora exige que as únicas vistas vivas
sejam as duas esperadas. Antes de retirar o cache, exige somente a vista
vazia. Uma vista histórica com referência explícita ou ainda aguardando
RCU impede avançar. Depois da última barreira, o registro inteiro precisa
estar vazio antes de autorizar o shutdown de RCU. Isso fecha a lacuna de
conferir apenas as referências dos mapas atuais.

**[M]** O ensaio cria uma vista histórica real: retém a vista de I/O e
desabilita/reabilita a região pelo motor nativo, substituindo mapa e cache.
O encerramento é recusado, preservando saída e estado, até devolver o pin
histórico e concluir sua retirada. Outro leitor RCU já ativo adquire um pin
na sua vista antiga durante a espera de encerramento. Esse pin tardio também
impede concluir a retirada do cache, mesmo após devolver o pin da vista vazia.
Só depois de devolver ambos, executar os callbacks e esvaziar o registro o
runtime pode continuar.

**[M]** A matriz nativa passou nos relógios legado e racional, com
**29 vistas criadas e 29 destruídas**, zero vivas e registro encerrado.
Os frees dos dois nomes e dos dois alvos de vista monitorados continuam
confirmados pelo allocator. As 16 instruções e os timestamps MMIO
**250/312/812/875 ns** permanecem iguais. Os três objetos de teste são
compilados com `-Werror`; o primeiro build estrito identificou dois avisos
na fixture, corrigidos sem desativar o gate. Esse ensaio é retido sem aceite.

**[M] Fechamento:** `2026-12-22-arm-historical-views-campaign.json` e seu
`-evidence.zip` auditam **14 casos**: duas observações da base, duas
retiradas corretas e dez detecções de controles negativos. Além dos controles
anteriores, omitir a proteção histórica inicial ou a histórica tardia é
detectado nos dois relógios. O positivo congela **733 entradas**, liga
**457 objetos** e substitui apenas fixture/runtime/memória. Foram conferidas
as **647 entradas de compilação distintas** da matriz, os snapshots e os
objetos efetivamente ligados. Fontes e artefatos publicados preservam os
bytes auditados; a DLL provedora, seus objetos imutáveis e os cinco artefatos
protegidos permanecem iguais.

**Limites:** composição experimental do bootstrap privado bem-sucedido;
produtores ainda precisam ser quiescidos antes do fechamento. O rastreio
cobre todas as vistas construídas pelas funções instrumentadas desse motor,
sem autorizar leitores arbitrários a continuar criando trabalho depois do
encerramento. Falhas parciais de bootstrap, adoção pela DLL pública, liberação
das regiões/máquina/barramento/acelerador/tipos QOM e recriação/unload continuam
pendentes. O plano integral e a auditoria das dependências permanecem abertos.

## Etapas 4/8: retirada dos espaços globais antes de encerrar RCU (22/12/2026)

**[M]** O novo probe usa os objetos nativos imutáveis da biblioteca aceita,
executa o runtime próprio, suas 16 instruções/IRQ/reset e a sequência real
de parada. A inspeção após essa parada encontrou os espaços globais de
memória e I/O ainda ativos, sem listeners/clientes/eventfds. A vista vazia
de memória tinha três referências legítimas: espaço, cache e referência
permanente. A vista de I/O tinha duas: espaço e cache. Também persistiam a
máquina QOM, seus três contêineres, duas regiões de memória, o barramento
System e o acelerador. Portanto liberar só CPU/TCG não autorizava recriação
nem unload; há trabalho posterior obrigatório.

**[C]** `runtime_spaces.h` e `memory-global-space-retire.inc` acrescentam
uma fase privada **antes** de `runtime_shutdown` encerrar RCU. Exige BQL,
CPU/instância retiradas, fibra dona retornada e limpeza de I/O sincronizada.
O preflight verifica os dois espaços esperados, ausência de usuários ativos
e as referências das vistas atuais. A primeira recusa preserva estado e
saída. Depois de aceitar, fecha a construção de novos cores, retira os dois
espaços e retorna progresso parcial enquanto espera as barreiras RCU.

Os callbacks de retirada podem enfileirar a destruição de FlatViews; por isso
há uma segunda barreira, com outro nó RCU. Só depois são apagados os ponteiros
obsoletos dos descritores estáticos. Uma referência devolvida tardiamente
mantém o fechamento pendente. O cache perde sua posse, e a referência
permanente da vista vazia é retirada por CAS em um caminho terminal próprio;
o `flatview_unref` comum conserva sua proibição de destruir essa vista.
Outra barreira confirma a destruição antes de continuar o shutdown. Repetir
o sucesso é idempotente. A primeira aceitação vincula a thread de retirada;
as chamadas seguintes de outra thread são recusadas. A composição conserva
a guarda original de owner do `runtime_close` antes de entrar nessa fase.

**[M]** `test_tcg_arm_machine.py` compõe somente os objetos de fixture,
runtime e memória em diretórios novos. Não altera os objetos aceitos nem
a DLL provedora. Antes de compilar, usa os mesmos flags de preprocessamento
para descobrir e congelar cabeçalhos, fontes e compilador; os insumos nativos
conhecidos são conferidos contra o inventário aceito. O caso positivo congela
**731 entradas** e liga **457 objetos**, dos quais apenas três são novos.
O conjunto reúne **630 entradas de compilação distintas**, incluindo fontes,
cabeçalhos, arquivos gerados e compilador; não são 630 bibliotecas.

**[M]** Nos relógios legado e racional, um leitor RCU real conserva a vista
de I/O enquanto os espaços são destacados. Os frees monitorados não ocorrem
até esse leitor sair; ele então se desregistra e é unido antes do shutdown.
Pins explícitos e listener causam recusa inicial. Outro pin criado durante
a espera impede concluir a retirada do cache até ser devolvido. Wrappers de
allocator confirmam os frees dos dois nomes e de **dois alvos de FlatView
monitorados** — isso não é a contagem de todas as vistas transitórias criadas
pelas republicações. Os descritores globais terminam zerados. RCU drena e
une sua thread, e TCG libera código/contextos como antes.

**[M] Fechamento:** `2026-12-22-arm-global-spaces-campaign.json` e seu
`-evidence.zip` auditam **dez casos**: duas observações da base, duas
retiradas corretas e seis detecções de controles negativos. Omitir a proteção
do pin, a barreira de graça ou o free da vista vazia é detectado nos dois
relógios. Todas as execuções mantêm os quatro timestamps MMIO
**250/312/812/875 ns**. A auditoria confere objetos, dependências efetivamente
incluídas, snapshots, logs, recibos e os cinco artefatos protegidos. A primeira
compilação recusou nós RCU que não estavam no início de sua estrutura; a
correção usa wrappers distintos com o nó no offset zero. Essa tentativa e
uma falha de leitura do depfile Windows são retidas sem aceite de runtime.

**Limites:** fase experimental após bootstrap privado concluído com sucesso
e teste de sua composição; falhas parciais de bootstrap ainda exigem sua
própria matriz de integração dessa fase. Não se promoveu essa composição:
a DLL pública aceita permanece inalterada. Exige produtores externos
quiescentes e devolução de todos os handles, incluindo históricos; a
inventariação geral de vistas históricas externas ainda não está aceita.
Não libera as regiões globais, máquina, barramento, acelerador, tipos QOM
ou todas as demais raízes de QEMU/GLib. Não autoriza recriação/unload e não
encerra o requisito de quatro modelos de execução, licenças ou velocidade
global. As 247 pendências do inventário continuam iguais e não representam
uma contagem de bibliotecas. O plano completo permanece em andamento.

## F401: HAL UART por DMA e máscaras de flags (22/12/2026)

**[C]** `stm32f401re-hal-dma.xml` seleciona DMA1, stream 5/canal 4 para
USART2_RX e stream 6/canal 4 para USART2_TX, herdando clocks, TIM2 e pinos
do perfil HAL anterior. Os limites são os do F401: SRAM de 96 KiB e Flash
de 512 KiB; não herda CCM, USART3 ou DMA2 do perfil F405.
Referência: [RM0368, tabela 28 e comunicação USART por DMA](https://www.st.com/resource/en/reference_manual/rm0368-stm32f401xbc-and-stm32f401xde-advanced-armbased-32bit-mcusstmicroelectronics.pdf).

**[C]** A execução do HAL original revelou duas recusas incorretas nas IPs
próprias. O HAL limpa o campo de seis bits de flags DMA com `0x3f`, incluindo
o bit sem flag dentro desse campo. IFCR agora ignora esse bit; os espaços
entre os campos continuam recusados. A escrita não afeta flags de outro
stream. O HAL também limpa TC por `USART_SR = ~TC`: os bits reservados e
somente de leitura são ignorados, conservando a alteração apenas dos flags
write-zero-clear RXNE/TC já implementados. Não altera a limpeza de erros
por leitura SR/DR nem os controles que permanecem não suportados.

**[M]** GCC `-O0`/`-O2`, com `-Werror`: **929.677 verificações DMA** e
**81.196 USART** por otimização. A matriz nova de IFCR percorre todos os
64 valores de cada campo nos oito streams, protege os demais streams e
confere recusa atômica dos espaços reservados. A matriz USART percorre
os 1.024 estados de flags e as quatro combinações de limpeza RXNE/TC,
incluindo máscaras com todos os bits superiores em um. As matrizes
periférica, burst, RCC e FLASH/PWR anteriores também passaram: **28 comandos**
de compilação/execução no total.

**[M]** O firmware usa `HAL_DMA_Init`, `HAL_UART_Receive_DMA`,
`HAL_UART_Transmit_DMA` e os handlers reais `HAL_DMA_IRQHandler` e
`HAL_UART_IRQHandler`. Os oito bytes saem da Flash, passam pelo fio físico
PA2→PA3 e chegam à SRAM. Há modo direto de byte e FIFO com empacotamento
memória de 32 bits/periférico de 8 bits. O callback UART TX completo espera
TC serial; a IRQ DMA TX ocorre antes do fim dos bits. TIM2 continua gerando
cinco callbacks do HAL em paralelo. A CPU não escreve DR para transmitir;
a leitura inicial SR/DR do HAL para limpar o receptor é conservada.

Os sete casos focados passaram: direto, FIFO, canal TX incorreto, fio
desconectado, parada com transferência ativa e duas recusas legadas.
Canal incorreto não publica dados; fio desconectado mantém TX sem receber.
A parada retira leases e impede novas escritas de memória, IRQs e wakeups.
O oráculo independente deriva células 8N1, grants HCLK, metade/conclusão
DMA, invalidations e deadlines TIM2 dos clocks registrados. As bordas do
circuito são amostradas a **5 ns**; a observação de IRQ pelo dono nativo
admite até **12 ns** após o deadline nominal, um período de instrução do
modelo a 84 MHz. Deadline de módulo e publicação de IRQ são distinguidos.

**[M]** A matriz passou **62/62**: cinco cenários nos seis fatores e
duas origens, mais duas recusas legadas. Os **60 traces temporais** passaram
no oráculo e são idênticos entre fatores/origens no mesmo cenário. O build
levou **19,77 s**, com **1.180 entradas congeladas**. A regressão completa
das IPs modificadas passou **1.988/1.988**; congelou **1.170 entradas**,
reutilizou **152 objetos** e compilou em **55,23 s**. O runner
focado evita compilar os firmwares anteriores, mas só retém um baseline
por hashes quando suas entradas de produção continuam iguais; as duas
mudanças acima exigem novos testes da base. Ensaios falhos ficam separados
dos aceitos, incluindo a colisão inicial do macro de fixture com o campo
FIFO do CMSIS e as primeiras recusas reais do HAL.

**[M] Fechamento:** `2026-12-22-arm-core-f401-hal-dma-campaign.json` e seu
`-evidence.zip`, em `engine/integration/qemu-static/results`, auditam
**2.064 casos**: 62 da nova matriz, sete focados DMA, 1.988 da regressão,
cinco focados da base e duas verificações com a DLL histórica. O host dessa
compatibilidade foi religado com as correções atuais. Os modelos C passaram
nos dois níveis de otimização; as provas independentes anteriores de 85
modos temporais, 14 DMA, nove bursts e 12 USART/DMA foram novamente
conferidas, assim como os caminhos HAL/clock do F401. Não apenas se reutilizou
um resultado antigo para as IPs alteradas.

A auditoria delimita as duas fontes de produção modificadas e confirma
**340 entradas anteriores de produção idênticas**, além da DLL provedora
e dos cinco artefatos protegidos. Confere fontes congeladas, objetos,
executáveis locais, descritor, limites, rotas DMA, versões HAL/CMSIS e
licenças. O Git recebe somente fontes próprias e evidência textual
compactada; os binários/objetos de teste e fontes vendor ficam fora dele.

**Limites:** DMA UART normal/direto/FIFO e callbacks HAL no F401. Não aceita
DMA de timer, circular/double buffer pelo HAL deste chip, demais periféricos,
latência física do barramento, equivalência de ciclos em silício, vazão
sustentada ou o chip completo. O requisito de velocidades continua global
a MCU/FPGA/CLP/gráficos, preservando dados e timestamps virtuais. O objetivo
integral das etapas permanece em andamento.

## F401: HAL UART2 e TIM2 por descritor (22/12/2026)

**[C]** `stm32f401re-hal-io.xml` estende o perfil HAL do F401 com USART2,
TIM2 e as rotas reais PA2/PA3 AF7 e PA0 AF1. Reutiliza integralmente as IPs
próprias e a DLL provedora já aceitas; não acrescenta implementação de
produção nem instancia USART3/PB11, ausentes neste pacote.
Referência de pinos: [DS10086, STM32F401RE](https://www.st.com/resource/en/datasheet/stm32f401re.pdf).

**[M]** O firmware compila as fontes reais e inalteradas do HAL 1.8.6
(UART, TIM, TIMEx e DMA, além de RCC/GPIO/Cortex) e CMSIS-device 2.6.12.
`HAL_UART_Receive_IT` recebe oito bytes por PA2→PA3 no circuito do Core;
`HAL_UART_Transmit` envia em 1 Mbaud, 8N1, usando APB1 a 42 MHz. O handler
USART2 chama `HAL_UART_IRQHandler`. As operações atômicas CMSIS usadas
pelo HAL permanecem originais. Os callbacks são apenas os da aplicação.

`HAL_TIM_Base_Init/Start_IT` configura TIM2 com PSC=83 e ARR=99, clock
nominal de 84 MHz e cinco IRQs espaçadas em 100 µs. O handler chama
`HAL_TIM_IRQHandler`; o quinto callback chama `HAL_TIM_Base_Stop_IT`.
A desconexão do fio conserva a transmissão e o timer, sem receber dados.
A parada durante a transmissão retira leases e torna inertes escritas,
IRQs e wakeups de USART/TIM/RCC. Startup sem extensão racional é recusado.

**[M]** Os cinco casos focados passaram. O oráculo independente calcula
os osciladores a partir das escritas RCC e da troca HCLK, preserva fase
racional e deriva as células 8N1, centros de RX e deadlines do timer.
Confere os bytes lidos de DR, RAM, cada IRQ e as bordas físicas observadas
com amostragem declarada de **5 ns**; não usa o encoder C do produto.
A primeira compilação identificou a dependência real de TIMEx e é retida
como ensaio de desenvolvimento, sem aceite. A campanha completa passou
**1.988/1.988**, com **36 execuções novas** nos seis fatores e duas origens,
além das duas recusas legadas. Bytes, leituras DR, bordas e IRQs são iguais
entre os fatores/origens no mesmo cenário. O build levou **39,38 s**, com
**1.168 entradas congeladas** e **154 objetos reutilizados**.

**[M] Fechamento:** o pacote `2026-12-22-arm-core-f401-hal-io-campaign.json`
e seu `-evidence.zip`, em `engine/integration/qemu-static/results`, auditam
**2.003 casos**: campanha completa, cinco focados iniciais, cinco focados
otimizados, duas verificações de compatibilidade/limpeza e três limites de
orçamento. Retêm os 85 modos temporais, 14 modos DMA, nove bursts M2M,
12 modos USART/DMA e os caminhos HAL/clock anteriores. As **342 entradas
de produção anteriores**, a DLL provedora e os cinco artefatos protegidos
permanecem idênticos. A evidência publicada contém apenas texto compactado.

O modo focado agora compila somente seu firmware/descritor e alvo Core:
**quatro comandos**, contra 167 na cadeia anterior; o build focado aceito
levou **14,34 s**. A primeira tentativa otimizada passou os testes, mas
falhou ao exportar metadados de firmwares deliberadamente não compilados.
O relatório foi corrigido e retestado. A auditoria distingue o snapshot da
campanha completa dos novos snapshots de runner/auditor e comprova que
nenhum byte de produção, guest, descritor ou oráculo mudou nesse ajuste.

**Limites:** caminho HAL assíncrono/interrupções e timer base nominal;
não aceita a suíte HAL inteira, DMA no F401, DMA de timer, latências de
silício, vazão sustentada ou o segundo chip completo. As velocidades
1,00×/1,50×/2,00×/2,50×/3,00× e Livre devem conservar dados e timestamps
virtuais em todo o LasecSimul, incluindo MCU, FPGA e CLP. A matriz funcional
não demonstra que cada máquina sustenta o fator selecionado. O objetivo
integral das etapas permanece aberto.

## F401: HAL real, FLASH/PWR e bit-band RCC no Core (22/12/2026)

**[C]** O perfil `stm32f401re-hal.xml` seleciona o controle de clock de
FLASH/PWR a 3,3 V e o alias bit-band de RCC_CR. O modelo próprio conserva
FLASH_ACR (latência, prefetch e controles de cache) e PWR_CR no subconjunto
VOS. O gate/reset PWR só é aceito quando selecionado. A troca RCC/native
é recusada antes da publicação se HCLK exceder a latência ou a escala de
tensão configurada. Reduzir latência de modo incompatível também é recusado.
Referência: [RM0368, interface Flash, PWR e RCC](https://www.st.com/resource/en/reference_manual/rm0368-stm32f401xbc-and-stm32f401xde-advanced-armbased-32bit-mcusstmicroelectronics.pdf).

O bit-band selecionado cobre apenas RCC_CR, cuja leitura é pura: cada
escrita de um bit entra na mesma transação de RCC que uma escrita direta.
Não ativa o dispositivo bit-band antigo do QEMU nem infere aliases para
registradores com efeitos de leitura. O acesso parcial é uma capacidade
privada e explícita do módulo FLASH_ACR; o caminho normal dos demais
módulos conserva a política de palavra de 32 bits. O HAL escreve a latência
por byte, preservando prefetch/cache no resto da palavra. O caminho de
palavra não faz o novo cast de capacidade parcial.

**[M]** O ensaio compila e executa **STM32Cube HAL 1.8.6** e **CMSIS-device
v2.6.12** já fixados no projeto. Compila as funções reais de HAL comum,
Cortex, RCC e GPIO e o `SystemInit` do CMSIS; não substitui `HAL_Delay`,
`HAL_GetTick` ou funções de clock. O handler da aplicação chama `HAL_IncTick`.
O firmware configura PLL/HCLK em 84 MHz, APB1 em 42 MHz, APB2 em 84 MHz,
lê PA1 ligado a uma fonte real do circuito e alterna PA0 com atrasos HAL.
Os binários e fontes de terceiros ficam no rascunho/checkout vendor, sem
novos objetos HAL no Core/DLL ou no Git. A evidência retém hashes, commits,
comandos e avisos de licença dos insumos.

**[M]** GCC `-O0`/`-O2` com `-Werror`: **8.666 verificações FLASH/PWR**
por otimização, além das matrizes RCC/DMA/USART anteriores. Os **nove casos
focados do Core** passaram: execução normal, latência insuficiente, VOS
incompatível, byte GPIO não autorizado, byte reservado FLASH, parada e
duas recusas de startup legado. As falhas recusadas preservam o estado
registrado e retiram os leases. O oráculo verifica retornos HAL, clocks,
oito ticks de atraso e tempos GPIO; confere tensões do circuito com
amostragem declarada de **1 µs**, sem alterar os timestamps exatos das
escritas digitais registradas. Os primeiros ensaios localizaram os acessos
bit-band e por byte que faltavam; seus relatórios ficam como experimentos
não aceitos.

**Limites:** isso aceita o caminho HAL de clock/GPIO/SysTick, não a suíte
inteira de periféricos HAL. Não implementa programação de Flash/OTP/options,
PWR_CSR/VOSRDY, baixo consumo, transientes analógicos, cache/wait-state
timing nem ciclos equivalentes ao silício; acessos não suportados nesses
blocos são recusados. A coerência configurada é nominal a 3,3 V, não uma
simulação da alimentação. O aceite nos seis fatores verifica dados e tempo
virtual, separado da vazão sustentada e da interface final. As etapas
restantes e o objetivo completo continuam abertos.

**[M] Fechamento:** campanha completa **1.950/1.950**, focada **9/9**,
compatibilidade histórica **2/2** e três limites de orçamento aprovados:
**1.964 casos aceitos**. Os seis cenários HAL totalizam **72 execuções**
nos seis fatores e duas origens, com o mesmo calendário virtual de GPIO,
clock e SysTick. Permanecem aprovadas as 60 execuções de clock e as 24 de
GPIO/EXTI F401 anteriores, além das regressões F405. Foram congeladas
**1.156 entradas**, reutilizados **133 objetos** e compilados os alvos
em **234,47 s**; a mudança nos tipos de módulo exigiu recompilação ampla.

O pacote `2026-12-22-arm-core-f401-hal-campaign.json` e seu `-evidence.zip`
retêm a topologia dos controles, traces HAL, hashes, versões, licenças e
proveniência, além dos 85 modos temporais, 14 modos DMA, nove bursts M2M
e 12 modos USART/DMA anteriores. A auditoria confere os commits e blobs
fixados dos insumos HAL/CMSIS, delimita quatro entradas de produção
alteradas e três novas, e confirma **335 entradas de produção inalteradas**.
A DLL provedora e os cinco artefatos protegidos ficam inalterados. As
tentativas que identificaram os acessos ausentes são retidas sem contar
como casos aceitos. O plano completo não está concluído.

## F401: RCC e limites de clock por descritor (22/12/2026)

**[C]** `stm32f401re-clock.xml` acrescenta o perfil nominal de clock ao
descritor F401RE. Os parâmetros RCC informam máximos de SYSCLK/HCLK,
PCLK1/PCLK2, mínimo de PLLN, máscara de GPIO e bits fixos de AHB1ENR.
Não há ramificação por nome de chip no modelo. Os perfis antigos com os
três parâmetros de prontidão conservam os limites e o estado inicial F405.
Um conjunto explícito de limites precisa estar completo e ser válido.

No F401, SYSCLK/HCLK ficam limitados a 84 MHz, APB1 a 42 MHz e APB2 a
84 MHz. AHB1ENR inicia em zero, sem CCM. A máscara RCC aceita os campos
GPIO previstos pelo RM0368; bancos/pads não selecionados no descritor não
ganham implementação por isso. Valores reservados, PLL inválido e tentativa
de ultrapassar o limite são recusados sem publicar o plano candidato.
Referência funcional: [RM0368, RCC](https://www.st.com/resource/en/reference_manual/rm0368-stm32f401xbc-and-stm32f401xde-advanced-armbased-32bit-mcusstmicroelectronics.pdf).

**[M]** GCC `-O0` e `-O2`, com `-Werror`: **667.491 verificações dos novos
limites RCC** por otimização, mais as **4.195 verificações RCC anteriores**
e as matrizes DMA/USART existentes. A enumeração independente cobre PLL,
divisores APB, gates e atomicidade de recusas. Os warnings antigos de
indentação em `st_rcc.c` foram corrigidos sem mudança de comportamento.

**[M]** Os oito casos focados do Core passaram. O mesmo firmware/harness
parametrizado executa **16 → 84 → 42 → 8 → 16 MHz**, com GPIO em circuito
elétrico, readiness IRQ, SysTick/WFI e parada antes de prontidão. O firmware
de overclock pede a configuração de 168 MHz usada pelo F405, e o perfil
F401 a recusa. Um oráculo independente em frações calcula os instantes de
troca e de IRQ; o harness verifica também rollback de transações e reset
de GPIO. Os testes preservam os casos originais do F405.

**Limites:** frequências e prontidão nominais, sem FLASH wait states/VOS,
tolerâncias analógicas ou equivalência de ciclos/latências do silício.
Não é aceite de firmware HAL completo, dos demais periféricos, da interface
final, do ciclo de vida global ou de vazão sustentada em 3,00x. A etapa 11
e o objetivo integral continuam em andamento.

**[M] Fechamento:** campanha completa **1.875/1.875**, focada **8/8**,
compatibilidade histórica **2/2** e três limites de orçamento aprovados:
**1.888 casos aceitos**. Os cinco cenários novos de clock totalizam
**60 execuções nativas** nos seis fatores e duas origens. O oráculo confirma
as mesmas trocas de frequência e IRQs em tempo virtual em toda a matriz.
Também permanecem aprovadas as 24 execuções GPIO/EXTI F401 anteriores.
A campanha congelou **1.005 entradas**, reutilizou **149 objetos** e
compilou os alvos em **17,49 s**.

O pacote `2026-12-22-arm-core-f401-clock-campaign.json` e seu `-evidence.zip`
retêm os parâmetros binários RCC, provas de clock, logs e proveniência,
além dos 85 modos temporais, 14 modos DMA, nove bursts M2M e 12 modos
USART/DMA anteriores. A auditoria delimita as quatro entradas de produção
alteradas e confirma **335 entradas de produção inalteradas**. A DLL
provedora e os cinco artefatos protegidos continuam inalterados.

## Segundo STM32: base F401RE por descritor (22/12/2026)

**[C]** `engine/chips/stm32f401re.xml` herda somente a família STM32F4,
sem herdar o mapa do F405. Declara Flash de 512 KiB, SRAM de 96 KiB, sem
CCM, e os 50 pads GPIO do LQFP64: PB11 está ausente. O descritor configura
85 posições de IRQ externa e quatro bits de prioridade. Os mesmos modelos
e adaptadores de produção GPIO/SYSCFG/EXTI atendem os dois dispositivos;
o harness deixou de depender de posições fixas de módulos.
Referências: [DS10086, mapa/pinos do F401RE](https://www.st.com/resource/en/datasheet/stm32f401re.pdf)
e [topologia de IRQ CMSIS da ST](https://github.com/STMicroelectronics/cmsis-device-f4/blob/master/Include/stm32f401xe.h).

O ensaio inicial identificou uma limitação real do framework: os comprimentos
de armazenamento precisavam ser múltiplos de 4 KiB. A ROM e os option bytes
do F401 têm finais parciais de página. O barramento próprio agora conserva
um limite válido por página; aloca backing alinhado e preenchido até o fim
da página para o provedor, mas não expõe o padding no seu mapa lógico.
Aliases conservam seus próprios limites. Uma operação que ultrapasse o
limite é recusada antes de alterar dados. O carregador contabiliza também
o arredondamento e o espaço de alinhamento no orçamento de armazenamento.
Não se aumentou artificialmente a região declarada do chip.

**[M]** A matriz independente de memória passou em **65.543 verificações**
por otimização GCC `-O0`/`-O2`, além das regressões existentes de memória/MMIO.
Percorre todos os 4.096 comprimentos de cauda, aliases menores/maiores,
cruzamentos de limite e ausência de escrita parcial em falhas. Os três
casos focados do Core passaram: carregador, GPIO em circuito elétrico e
EXTI com IRQ/WFI. Os fixtures incluem stack no topo da SRAM, imediatamente
acima, na CCM ausente e no endereço usado pelo F405, além do fim da Flash.

**Limites:** integração experimental pela API checked, a HSI nominal de
16 MHz. Não é catálogo/interface final, HAL, aceite a 84 MHz, implementação
do bootloader ROM/OTP/option programming nem aceite completo do F401.
Clocks, demais periféricos e firmware HAL real continuam necessários para
concluir a etapa 11. O objetivo completo das etapas permanece aberto.

**[M] Fechamento:** campanha completa **1.812/1.812**, focada **3/3**,
compatibilidade histórica **2/2** e três limites de orçamento aprovados.
São **1.820 casos aceitos**, com **24 execuções nativas F401**: GPIO e
EXTI nos seis fatores, sob relógio legado e racional. O carregador aprovou
**9 entradas válidas e 37 recusas** para o F401. Um orçamento que cobre
somente os bytes lógicos ou fica um byte abaixo da alocação real é recusado;
o limite exato é aceito. O ensaio completo congelou **1.002 entradas**,
reutilizou **147 objetos** e compilou os alvos em **34,96 s**.

`2026-12-22-arm-core-f401-campaign.json` e seu `-evidence.zip` preservam a
topologia literal, limites/aliases, logs e proveniência, mais as provas dos
85 modos temporais, 14 modos DMA, nove bursts M2M e 12 modos USART/DMA do
F405. A auditoria confirma **335 entradas de produção inalteradas**; as
quatro diferenças autorizadas são o barramento, seu contrato de caudas,
o armazenamento do chip e o orçamento do carregador. Adaptador, modelos de
periféricos, DLL provedora e cinco artefatos protegidos ficam inalterados.
O primeiro ensaio falho fica retido como experimento não aceito.

## USART com bursts de memória no Core (22/12/2026)

**[C]** O firmware de integração agora programa MBURST INCR4/INCR8 nas
duas direções USART2/3, além de INCR4 com circular e double buffer. Mantém
PSIZE/MSIZE de byte e DR periférico fixo, sem burst no registrador USART.
O harness registra as escritas DMA separadamente de GPIO/USART. O oráculo
confere os quatro streams, campos de burst, larguras, FIFO e buffers, além
dos dados, formas de onda elétricas e IRQs. Assim, não aceita uma execução
em modo direto como prova de configuração em burst.

**[M]** Os oito casos focados passaram. A recepção completa cada grupo com
um acesso DR seguido de quatro ou oito escritas de memória nos HCLKs
futuros. O oráculo calcula essas IRQs e as bordas seriais sem usar o encoder
do produto. Circular e double buffer completam dois grupos por direção.

**Limites:** estes cenários usam oito bytes por direção e grupos de quatro
ou oito bytes. Não concluem bursts INCR16 com USART, flow controller
periférico, contenção/wait states ou latências do silício. O aceite dos seis
fatores verifica dados e tempo virtual; vazão sustentada continua separada.

**[M] Fechamento:** campanha completa **1.787/1.787**, focada **8/8** e
compatibilidade histórica **2/2**. O teste de parada da campanha completa
usa o firmware INCR8, retira leases e verifica callbacks posteriores inertes.
O pacote `2026-12-22-arm-core-usart-burst-campaign.json` e seu
`-evidence.zip` retêm **1.797 casos aceitos**, com os 12 modos USART/DMA nos
seis fatores e duas origens, nove modos de burst M2M, 14 modos DMA anteriores
e 85 modos temporais anteriores. Fontes e objetos têm proveniência congelada;
provedor e cinco artefatos protegidos permanecem inalterados. Não é aceite
completo do chip, da licença, do ciclo de vida global ou de vazão sustentada.

## DMA: bursts INCR4/8/16 e arbitragem por porta (22/12/2026)

**[C]** O modelo próprio `st_dma` mantém o grant de cada porta AHB até
terminar o burst contratado, inclusive quando a requisição cai ou o software
pede parada. PL e desempate por stream voltam a valer ao liberar a porta.
Reserva espaço/dados para o grupo inteiro; caudas e flushes usam acessos
simples. Configuração incompatível entre largura, burst e threshold gera
FE antes de acessar o barramento. Modo direto limpa os campos de burst.
Gate preserva o grupo; reset e erro liberam os grants.

**[M]** GCC `-O0` e `-O2`: **1.113.666 verificações de burst** por
compilação, mais **924.013 M2M**, **278.567 periféricas**, **64.812 USART**
e **4.195 RCC**. Quatro testes antigos que recusavam bits de burst foram
substituídos pela matriz das configurações agora suportadas. A matriz cobre
oito streams, larguras, thresholds, contagens residuais, circular/double
buffer, prioridade, portas independentes, queda de request, parada e
fronteiras. Os ensaios iniciais descobriram um resíduo abaixo do threshold
que bloqueava a próxima reserva completa; agora o modelo drena esse resíduo
sem polling ocioso de HCLK.

**[M]** Os **13 casos focados do Core** passaram. Firmware ARM programa
bursts de byte, meia palavra e palavra, packing, cauda de 60 bytes e FE;
verifica SRAM e invalidação dos dois aliases de código executável antes
da CPU executar o código modificado. Um oráculo independente calcula as
IRQs pelo número de beats e fase racional de HCLK. FE é publicado no próximo
limite de instrução, antes de qualquer transferência. Parada retira leases
e torna inertes os callbacks futuros.

**Limites:** tempos nominais, sem contenção da CPU, wait states ou equivalência
com latências do silício. Grupos completos que cruzem 1 KiB ou o limite de
endereçamento são recusados sem efeitos na chamada; isso não inventa TE
do hardware. Flow controller periférico, outros IPs e aceite de bursts USART
com fios no Core seguem pendentes; bursts P2M/M2P estão cobertos no modelo C.
Os seis fatores são requisitos transversais: igualdade de dados e tempo
virtual não comprova vazão sustentada de 3,00x. O plano completo segue aberto.

**[M] Fechamento:** campanha completa **1.739/1.739**, focada **13/13** e
compatibilidade/limpeza com DLL histórica **2/2**. A campanha final congelou
**947 entradas**, reutilizou **147 objetos** e compilou os alvos em **18,16 s**.
O pacote `2026-12-22-arm-core-dma-burst-campaign.json` e seu `-evidence.zip`
retêm **1.754 casos aceitos**, nove modos de burst nos seis fatores e duas
origens, oito modos USART/DMA, 14 modos M2M anteriores e 85 modos temporais
anteriores. Incluem os ensaios falhos de desenvolvimento como experimentos
não aceitos. Provedor e cinco artefatos protegidos permanecem inalterados.
Este lote não encerra as etapas 0–11, periféricos restantes, ciclo de vida
global, licenças, interface/catálogo, segundo chip ou aceite de desempenho.

O desenvolvimento do LasecQEMU aprovado sobre a auditoria do [documento 84](84-auditoria-lqemu.md), na ramificação `lqemu`. Cada
etapa registra a linha de base, o que mudou, os testes, os benchmarks, as divergências, as decisões e as limitações. A versão estável
continua saindo do `main`; o QEMU de referência (`devices/qemu-esp32`) continua inteiro.

Marcas, como no documento 84: **[M]** medido, **[C]** do código, **[H]** hipótese.

## Requisito transversal: velocidade escolhida pelo usuário (18/12/2026)

Pedido explícito do usuário: o LasecSimul deve permitir escolher a velocidade de execução do sistema, como o controle de
reprodução do YouTube. A execução começa em **1,00× (tempo real)** e deve oferecer **1,50×, 2,00×, 2,50× e 3,00×**.
Em 3,00×, três segundos de tempo simulado devem transcorrer por segundo de relógio do hospedeiro, quando houver capacidade
de processamento. Esse requisito deve orientar todas as etapas do LQEMU, incluindo a integração no Core, relógios, eventos,
sinais, memória/MMIO, DMA, periféricos, múltiplos MCUs e saída de áudio.

O fator acelera a evolução do **sistema simulado inteiro** em relação ao tempo real. Não altera a frequência nominal do MCU,
os divisores dos periféricos, baud rates ou a relação temporal entre componentes no tempo virtual. CPU, timers, interrupções,
UART/SPI/I2C, DMA e fios devem continuar concordando sobre os mesmos instantes simulados. Acelerar somente a CPU não atende.
O controle deve atuar no ritmo entre tempo virtual e relógio do hospedeiro, separado do modelo de tempo interno.
Representar os fatores sem erro acumulativo (por exemplo, razões 1/1, 3/2, 2/1, 5/2 e 3/1).

O seletor precisa mostrar a velocidade solicitada e permitir verificar a velocidade efetivamente alcançada. Se a máquina não
sustentar o fator, o sistema deve informar a taxa real; não pode omitir instruções/eventos, relaxar a correção ou anunciar
3,00× sem alcançá-lo. Pausa e retomada precisam preservar o tempo virtual e reancorar o ritmo no hospedeiro sem saltos.
O desenho deve comportar mudança de velocidade durante a execução, preservando estado e ordem de eventos; a interface
final e o tratamento perceptivo do áudio ainda precisam de definição e validação próprias.

**Critérios de aceite pendentes:** testar cada fator com o mesmo firmware e entradas marcadas em tempo virtual; comparar
resultados, timestamps e ordem dos eventos; medir tempo virtual/tempo real após o aquecimento; cobrir pausa/retomada,
troca de fator, várias placas comunicando e cargas com áudio/DMA. A precisão temporal deve ser a mesma em todas as velocidades.
A seleção de 3,00× é funcionalidade requerida; sustentá-la em cada carga depende de benchmark, não de uma suposição.
Este registro acrescenta um requisito de produto/arquitetura. O seletor e a medição separada de circuito/MCU foram implementados na extensão em 19/12/2026 (registro ao final); o aceite da aceleração do sistema inteiro continua pendente.

**Ampliação explícita do usuário (20/12/2026):** além dos cinco fatores fixos,
oferecer **Livre**, no máximo que o computador conseguir sustentar com
correção. O requisito é de todo o **LasecSimul**, incluindo MCUs/LQEMU,
ESP32, FPGA, CLP e demais componentes ou motores de execução. Não é uma
opção exclusiva da emulação de microcontroladores.

Livre remove o limite de ritmo do hospedeiro (`realTimeRate=0`); não altera
os relógios virtuais, as frequências dos dispositivos, os passos lógicos,
a ordem dos eventos nem os timestamps das amostras. A taxa efetivamente
alcançada continua sendo medida e mostrada. Por exemplo, **cinco minutos
virtuais a 5,00x sustentados consomem um minuto real**. Esse exemplo não é
promessa de 5,00x no modo Livre: sua taxa depende da carga e do computador.

Os gráficos, analisadores e demais consumidores devem receber os dados no
instante **virtual** correto, com a mesma amostragem e ordem; o intervalo
de chegada no tempo real pode ser menor. O eixo de cinco minutos simulados
continua representando cinco minutos, mesmo que a execução leve um minuto
real. Repintura da interface e transporte não podem perder dados/eventos
necessários apenas para anunciar uma taxa maior. Se algum consumidor não
sustentar o fluxo, deve-se controlar o fluxo e informar a taxa real.

O aceite deve cobrir os fatores fixos e Livre em cada motor, além de cenários
mistos MCU/FPGA/CLP, gráficos e entradas marcadas no tempo virtual. Deve
comparar os dados, timestamps e ordem com 1,00x, cobrindo pausa/retomada e
troca de modo. **Corrigir a regressão de IRQ a 100 kHz do runner próprio é
uma pendência obrigatória**, não apenas um resultado a registrar. As provas
anteriores de capacidade insuficiente não aprovam essa regressão.

Primeira correção de suporte (18/12/2026): o Core já possui `realTimeRate` para o ritmo do Scheduler. Ao mudar essa taxa,
uma espera em curso podia continuar até o prazo calculado com a taxa anterior. O setter agora publica a mudança sob o
mutex da espera e acorda a worker; o predicado reconhece a mudança e o ciclo seguinte recalcula sua âncora.
O teste `testSpeedChangeInterruptsOldPacingDeadline` cobre os fatores 1,00×, 1,50×, 2,00×, 2,50× e 3,00×, saindo de uma
espera longa e verificando os mesmos cinco timestamps e sua ordem. É validação do Scheduler isolado, não um benchmark
de precisão da taxa nem aceite do sistema completo: MCU, áudio, interface e taxa efetiva continuam pendentes.

O modo existente de MCU `realtime` inclui dilatação de instruções quando o host não sustenta a carga. Isso precisa ser
revisto no aceite da nova velocidade: não se deve confundir aumentar `realTimeRate` no Scheduler com garantir 3,00×
para o firmware. A campanha final deve conferir os ciclos efetivos do MCU e sua relação com os eventos do circuito,
incluindo a indicação explícita de desempenho insuficiente. O teste isolado acima não cobre essa dilatação.

Validação da correção: Core Release recompilado e suíte `scheduler` aprovada, incluindo os cinco fatores.

Validação adicional limitada à UART (18/12/2026): o teste de entrada pelo monitor
recebeu seis rajadas de 1.024 bytes por fator solicitado 1,00×/1,50×/2,00×/2,50×/3,00×.
A soma de ciclos ficou a até 2 ciclos do oráculo BRR, sem erros de dados/flags.
O modo sem limite também passou, com diferença de 4 ciclos. São provas de
precisão desta recepção sob esses fatores configurados; **não medem a velocidade
efetivamente alcançada nem concluem o aceite de 3,00× do sistema inteiro**.
Evidência em `engine/integration/qemu-static/results/2026-12-18-uart-paced.json`.

## Ordem aprovada

| Etapa | Conteúdo | Situação |
|---|---|---|
| 0 | completar os benchmarks e congelar a referência | feita |
| 1 | criar a estrutura do LQEMU | feita |
| 2 | interface de CPU | API v1/conformidade sintética feitas; API v2 e backend ARM experimentais; integração e aceite no Core pendentes |
| 3 | eliminar processamento ocioso (P1, P2, P3) e o custo de sincronizar o tempo | feita: aceite completo passou, QEMU promovido no ramo |
| 4 | integração como biblioteca (P5, quatro modelos de execução) | em andamento: DLL ARM v2, extensão racional de frequência, cliente MSVC e integração experimental Core/IPC verificados; fila própria, dependências e teardown global completos pendentes |
| 5 | descritores XML (STM32F405, depois F401) | em andamento: XML, compilador, leitor binário e construção privada da CPU por metadados v3; importação de registradores pendente |
| 6 | motor de tempo e eventos | clocks, fatias da CPU, WFI e SysTick ligados experimentalmente à fila própria na thread do Core; equivalência temporal, demais eventos e aceite pendentes |
| 7 | motor de sinais | SPI síncrono integrado; UART/fio/RX racionais experimentais, 56 comparações com/sem analisador aprovadas; transporte com fase e aceite completo pendentes |
| 8 | memória e MMIO | integração experimental no TCG de DBGMCU, armazenamento por descritor, tradução física e bit-band SRAM; construção, ciclo de vida, busca, cache, publicação, diferenças de vistas e transações próprias; restante do framework antigo e aceite completo pendentes |
| 9 | primeiro STM32 no motor novo | em andamento: GPIO, SYSCFG/EXTI, IRQ, RCC dinâmico, TIM2/TIM3 com contador, comparação/PWM nos dois alinhamentos, captura, TI slave/encoder, ETR, AF, sincronização ITR/TRGO e captura interna TRC, além de USART2/3 assíncronas em full duplex por metadados ligados experimentalmente ao Core; demais funções/periféricos e aceite completo do chip pendentes |
| 10 | DMA e periféricos de alto desempenho | em andamento: DMA2 M2M com bursts INCR4/8/16, caudas e FE; DMA1 ligado às requisições de USART2/3 por metadados, com FIFO/packing, modo direto, circular/double buffer, prioridades, IRQ e RCC experimentais no Core; bursts de memória INCR4/8 com USART, incluindo circular/double buffer, verificados; INCR16 USART, outros periféricos, matriz de barramento e aceite físico/completo pendentes |
| 11 | segundo STM32 só por descritor | em andamento: F401RE com memória/pacote, GPIO/EXTI, RCC nominal até 84 MHz, HAL real de clock/GPIO/SysTick com controles FLASH/PWR, UART2 pelo circuito, TIM2 por IRQ e UART/DMA1 direto/FIFO com callbacks HAL; demais funções, periféricos HAL e aceite completo do segundo chip pendentes |

Depois: ESP32, ESP32-S3, AVR e RISC-V.

## Etapa 0: benchmarks e referência congelada

**A referência**: a versão v0.0.136 (tag `v0.0.136`, commit `3b78a10f0`), QEMU xtensa `7a8ab2f7…`, arm `2fc5b208…`. Os
executáveis estão no git com a tag; `scripts/qemu.py rollback` e o próprio git os recuperam.

**O que entrou**: a suíte `engine/benchmarks` ([README](../engine/benchmarks/README.md)):

- `run.mjs`: roda casos contra a referência e uma candidata em rodadas intercaladas, guarda cada rodada, a máquina e os hashes num
  JSON;
- os firmwares de medição que estavam só na pasta de rascunho das sessões anteriores, agora no repositório: as cargas de SPI do estudo
  dos documentos 81–83, o custo de um acesso, o HAL, o ocioso, e o SPI do ESP32 (projeto PlatformIO com uma variante por ambiente);
- três benchmarks que faltavam (documento 84, seção 24.2): ponto flutuante (`fp`) e interrupções periódicas a 10, 50 e 100 kHz
  (`irq-*`).

Ainda faltam (seção 24.2 do documento 84): FreeRTOS com várias tarefas, timers simultâneos, I2S com áudio por DMA, ADC com DMA, dois MCUs
conversando, e o cenário de servidor com oito sessões. Entram nas etapas em que forem o critério.

**A linha de base** [M] (`engine/benchmarks/reference/v0.0.136.json`, 5 rodadas, mediana; máquina sem sessões ativas):

| Caso | Referência | Caso | Referência |
|---|---|---|---|
| STM32 SPI 42 MHz, só envio | 606 ns/byte | ESP32 SPI 40 MHz, `transfer()` | 1.291 ns/byte |
| STM32 SPI 42 MHz, `transfer()` | 969 ns/byte | ESP32 SPI 40 MHz, `writeBytes()` | 135 ns/byte |
| STM32 SPI 42 MHz, DMA | 222 ns/byte | ESP32 SPI 5 MHz, `writeBytes()` | 194 ns/byte |
| STM32 SPI 5,25 MHz, só envio | 972 ns/byte | ESP32 cálculo e `printf` | 9,50x |
| STM32 `HAL_SPI_Transmit()` | 555 ns/byte | ESP32 I2C | 4,96x |
| STM32 leitura de periférico | 92 ns | ESP32 ADC | 11,5x |
| STM32 ponto flutuante | 3,43x | ESP32 LEDC | 24,4x |
| STM32 interrupção 10/50/100 kHz | 16,3x / 4,26x / 2,14x | ESP32 I2S | 27,4x |
| STM32 UART / I2C / GPIO / PWM / ADC | 1,36x / 2,74x / 2,47x / 3,01x / 14,7x | ESP32 dois núcleos | **0,66x** |
| STM32 ocioso, tempo real | 10 % de um núcleo | ESP32 piscando LED, tempo real | 7 % |

O mais fraco: **o ESP32 com os dois núcleos ocupados não chega ao tempo real** (0,66x). Os tempos por byte do SPI dão o tempo real a
40/42 MHz quando ficam abaixo de 190–214 ns.

## Etapa 1: a estrutura

`engine/` ([README](../engine/README.md)), com as pastas da arquitetura definitiva: `cpu/`, `core/`, `signal/`, `periph/`, `ip/`,
`chips/`, `integration/`, `third_party/`, `tests/`, `benchmarks/`. Cada pasta diz o que vai abrigar e em que etapa. O código é C11 sem
dependências (compila no MSVC do Core e no GCC do QEMU); `engine/CMakeLists.txt` compila e testa com CTest.

Diferenças em relação à hipótese da seção 30 do documento 84: `ip/` e `chips/` no lugar de `vendors/` e `devices/` (o que se
reaproveita entre chips é a versão da IP); o TCG não ganha cópia em `third_party/` enquanto for usado de dentro do QEMU de
referência.

## Etapa 2: a interface de CPU

`engine/cpu/include/lqemu/cpu.h`, versão 1: uma tabela de funções (`LqCpuEngine`) que cada mecanismo de execução implementa.

- `run(cpu, orçamento)` executa até gastar o orçamento **em ciclos** (não em instruções), dormir, ou ter de voltar; nenhuma chamada por
  instrução;
- regiões de memória comum (acesso direto pelo código gerado) e de MMIO (chamam o MCU Engine);
- cada acesso de MMIO leva o ciclo exato em que acontece, e devolve até quando o valor vale, se pode ser repetido e se a CPU deve voltar;
- linhas de interrupção, contador de ciclos, registradores e memória para o GDB, breakpoints, watchpoints, invalidação de código e
  salvar/restaurar o estado.

`cycles_per_instruction_exact` diz se o mecanismo já soma o custo real de cada instrução ou ainda conta um ciclo por instrução, como o
icount do QEMU de referência: o tempo por ciclo é da etapa 6, e não se confunde com o tempo por instrução.

Para a interface ser testada antes do TCG, uma CPU de teste (`cpu/test/lqemu_test_cpu.c`) executa listas de operações com custo em
ciclos. O teste de conformidade (`tests/cpu_api_test.c`) vale para qualquer mecanismo: orçamento nunca ultrapassado, instrução inteira
ou nada, ciclo exato do MMIO, sono e despertar por nível de linha, pedidos de saída. Passa (MSVC, `/W4` sem avisos).

**O adaptador do TCG** (`cpu/tcg/`) precisa do QEMU compilado como biblioteca, que é o protótipo P5 da etapa 4: só ali o MCU Engine
passa a conduzir a CPU. Por isso a etapa 2 entrega a interface e a conformidade, e o primeiro mecanismo real chega com a etapa 4.

## Etapa 3: o processamento ocioso e o custo de sincronizar o tempo

### O diagnóstico [M]

Um STM32 dormindo em `WFI`, acordado só pelo SysTick a 1 kHz, gastava 10 % de um núcleo no QEMU e 3 % no Core, em tempo real. O
rastreio do passo travado (`LASECSIMUL_LOCKSTEP_TRACE=1`) mostrou a causa, que não é o SysTick:

- o Core publica o horizonte (até onde o QEMU pode ir) ~10 mil vezes por segundo, sempre 5 ms à frente do próprio relógio;
- em tempo real, o relógio do Core anda em passos de ~0,4 ms (o ritmo em que ele dorme e acorda), e cada passo tocava a campainha do
  QEMU;
- o QEMU, parado no horizonte, acordava, andava 0,4 ms de tempo do chip (13 µs de computador) e parava de novo: **2.600 sincronizações
  por segundo** para um chip sem nada a fazer.

No ESP32 piscando um LED o quadro é outro: ~300–400 sincronizações por segundo, mas cada uma executa ~0,3 ms de computador. O FreeRTOS dos
dois núcleos acorda a 1 kHz e o tratador roda de verdade; ali o custo é o de executar e de entrar e sair do código traduzido a cada
interrupção, não o de sincronizar.

### P2: o QEMU só segue quando o horizonte anda uma passada

`LASECSIMUL_LOCKSTEP_STRIDE_US` (2.000 por padrão; 0 desliga; o Core e o QEMU leem a mesma):

- **QEMU** (`system/vnext_b.c`): parado no horizonte, com os núcleos dormindo ou com o Core no ritmo do tempo real, só volta a andar
  quando o horizonte do Core passou 2 ms do ponto em que parou. No ritmo livre, um chip ocupado segue cada passo, como antes.
- **Core** (`McuComponent::publishLockstepTime`): no tempo real, toca a campainha só quando o pedido do QEMU foi atendido ou quando o
  horizonte andou uma passada desde o último toque.

O horizonte é só a permissão de andar: o firmware vê o mesmo, nos mesmos instantes; o horizonte de entrada (quando uma leitura de
GPIO precisa do Core) não muda.

Resultado no STM32 ocioso [M] (5 rodadas, mesmo executável, passada ligada contra desligada): sincronizações 2.600 → 350 por segundo;
**QEMU 9–14 % → 1–3 % de um núcleo**; total com o Core 14 % → 4 %; ritmo 1,000x em todas as rodadas (sem deriva). No ESP32 ocioso
não muda (5 % contra 5 %), pelo motivo acima.

### P1: girar só com núcleos sobrando

`vnext_spin_until` (QEMU) e `Scheduler::artifactAnsweredSoon` (Core) já giravam até 50 µs com uma "confiança" que cai quando o giro
falha. Agora olham também a máquina: girar pede dois núcleos ociosos, medidos a cada 100 ms (`GetSystemTimes`; `/proc/stat` no Linux).
`LASECSIMUL_SPIN_SPARE=0` volta ao de antes. Numa máquina ociosa não muda nada, por construção; o efeito só aparece num computador cheio
(o cenário de servidor, ainda a medir).

### P3: onde a thread da CPU roda

`LASECSIMUL_PLACE=ideal` (dica ao Windows) ou `affinity` (presa a um núcleo físico), escolhendo a cada 2 s o núcleo físico mais
ocioso, com preferência por um sem o par de hyper-threading ocupado. Com a máquina ociosa [M]: `ideal` não muda nada; `affinity` dá
+14 % no GPIO e +4 % no I2C do STM32, mas −10 % no I2C do ESP32 (dois núcleos numa thread). Fica desligado por padrão até o cenário de
servidor, com a máquina cheia, decidir.

### P5a: quanto custa trocar a vez [M]

`engine/integration/bench/sync_bench.c`, uma ida e volta entre dois lados, mediana de 5 lotes de 20 mil:

| Forma | µs por troca |
|---|---|
| chamada direta (a thread de simulação executa o MCU) | 0,002–0,003 |
| duas threads girando | 0,065 |
| duas threads, gira 50 µs e dorme (`WaitOnAddress`) | 0,08–0,09 |
| duas threads, Events | 8,1–8,6 |
| dois processos, Events com nome (o vNext-B de hoje) | 7,9–8,2 |

**A fronteira entre processos não custa nada a mais**: o que custa é uma thread dormir e outra acordá-la, no mesmo processo ou não.
Levar o QEMU para dentro do Core com threads separadas não cumpre a meta de ≤ 2 µs sem girar; a thread de simulação executando o MCU
ela mesma cumpre com folga. É a evidência para a etapa 4.

### O custo de sincronizar em tempo real [M]

Suíte `realtime` (`run.mjs`): cada carga a 1,00x, processador do QEMU + do Core, 5 rodadas; passada ligada contra desligada:

| Carga | Com a passada | Sem | | Carga | Com a passada | Sem |
|---|---|---|---|---|---|---|
| STM32 UART contínua | 143 % | 142 % | | ESP32 cálculo e `printf` | 13 % | 16 % |
| STM32 GPIO contínuo | 87 % | 92 % | | ESP32 I2C | 25 % | 26 % |
| STM32 I2C contínuo | 77 % | 80 % | | ESP32 ADC | 17 % | 17 % |
| STM32 PWM | 41 % | 67 % | | ESP32 LEDC | 11 % | 13 % |
| STM32 ADC | 30 % | 27 % | | ESP32 I2S | 7 % | 7 % |

Nas cargas em que o sinal volta pelo circuito ao próprio MCU (o TX ligado ao RX, uma saída a uma entrada com interrupção), o
rastreio mostra a causa: **20 a 41 mil sincronizações por segundo**, cada uma com trabalho real (2,6 a 29 µs no Core, 4 a 9 µs no
QEMU). Somadas, sincronizações × trabalho dão 31 a 76 % de um núcleo; o medido é 90 a 153 %. **A diferença, de metade a dois terços
do gasto, é um lado girando ou acordando enquanto espera o outro.** Girar menos não resolve: dormir e acordar custa ~8 µs cada vez.

## Etapa 4: o QEMU executado pela thread de simulação (P5), antecipada

O modelo que elimina a espera é o que o P5a mediu como 3.000 vezes mais barato: a thread de simulação do Core executa o MCU ela mesma.
Para isso sem reescrever o QEMU, **fibras do Windows**:

- o QEMU vira uma DLL (`lqemu-<arq>.dll`, os mesmos objetos do executável mais `system/lqemu-dll.c`); o laço principal dele roda numa
  thread do processo do Core, como antes rodava no processo dele;
- `LASECSIMUL_INPROC_FIBER=1`: o laço da vCPU não ganha thread (`tcg-accel-ops-rr.c`); vira a função de uma fibra que o Core cria na
  worker do Scheduler. Onde a vCPU dormiria (esperando a partida, todos os núcleos ociosos, parada no horizonte), ela solta a BQL e
  devolve a vez à fibra do Core. Um chute de outra thread (`qemu_cpu_kick`) toca a campainha de sempre, que acorda a worker;
- no Core (`LASECSIMUL_QEMU_INPROC=fiber`): `QemuProcessManager` carrega a DLL em vez de abrir um processo, e
  `Scheduler::artifactAnsweredSoon`, onde a worker giraria ou dormiria esperando o QEMU, executa a fibra (`ArtifactPort::drive`) até
  ela devolver a vez;
- o protocolo vNext-B não muda (a mesma memória compartilhada, os mesmos anéis); muda quem executa a vCPU e quando.

Os quatro modelos pedidos saem da mesma base: processo separado (como hoje, sem a variável), biblioteca com thread própria (a DLL sem
`LASECSIMUL_INPROC_FIBER`), biblioteca na thread de simulação (as duas variáveis), e um conjunto de threads (cada thread do conjunto
hospeda as fibras de alguns MCUs; a fazer depois de medir o terceiro).

Limitações do protótipo: um MCU por processo do Core (o QEMU tem estado global; vários pedem cópias da DLL), e o QEMU só termina
com o processo. O processo separado continua o padrão.

### O aceite da etapa 3 e a promoção

`qemu.py test` sobre a compilação oficial com P1, P2 e P3 (QEMU) e o Core com P1 e P2: **tudo passou**, partida e reinício 0 de 25
falhas. Promovido no ramo `lqemu` (xtensa `b7a9b725…`; o anterior, `7a8ab2f7…`, volta com `qemu.py rollback`).

### Primeira medição na thread de simulação [M]

STM32, UART contínua a 1,00x: processo separado 175 %; dentro do Core **0,85x** com 132 %. A worker do Scheduler ficava em 99 % e o
laço principal do QEMU em 25 %: a vCPU, antes de devolver a vez, se marcava dormindo (`artifactAwake` par), e cada publicação do Core
tocava a campainha do QEMU; o laço principal acordava, tomava a BQL (disputando com a fibra), liberava a vCPU e chamava o Core de
volta por outro Event. Duas threads acordadas a cada sincronização, as mesmas ~19 µs de antes (`avg_wake_to_observe_ns`).

Duas correções no QEMU, só no modo fibra:

- `vnext_b_lockstep_sleep`: a fibra nunca se marca dormindo. Quem a executa é o Core, quando espera por ela, e ela olha o lado do Core
  nessa hora. O Core deixa de tocar a campainha do QEMU por sincronização;
- `lqemu_inproc_kicked`: um chute dado na própria thread do Core (uma liberação feita pela fibra) não chama o Core de volta: ele olha
  quando a vez voltar.

Com elas: **1,00x, 75 %, e `avg_wake_to_observe_ns` de 19 µs para 0,03–0,07 µs**.

### Processo separado contra thread de simulação [M]

`run.mjs --suite realtime,idle`, as cargas do STM32, 5 rodadas intercaladas, o mesmo executável (`--env-b
LASECSIMUL_QEMU_INPROC=fiber`); processador do QEMU + do Core; **1,00x em todas as rodadas das duas**
(`results/2026-12-17-13-21-p5-fibra.json`):

| Carga (STM32, tempo real) | Processo separado | Thread de simulação | Redução |
|---|---|---|---|
| UART contínua | 147 % | **66 %** | −55 % |
| I2C contínuo | 78 % | **37 %** | −53 % |
| GPIO contínuo | 84 % | **33 %** | −61 % |
| PWM | 43 % | **31 %** | −28 % |
| ADC | 28 % | **8 %** | −71 % |
| ocioso (WFI, SysTick 1 kHz) | 4 % | **2 %** | −50 % |

O QEMU separado gastava 7 a 76 % de um núcleo; dentro do Core, o total fica perto do que o Core sozinho gastava antes. O que sumiu é
a espera: girar, dormir e acordar. Nesta máquina (32 núcleos sobrando) o processo separado ainda girava; num computador cheio, sem
giro, cada sincronização pagaria o despertar inteiro, e a diferença tende a ser maior [H].

Regra do Core (`QemuProcessManager::Inproc::claim`): só roda dentro do Core o MCU cuja arquitetura tem a biblioteca (hoje só
`lqemu-arm.dll`) e um por processo; os outros, e um segundo MCU, continuam em processo separado.

Falta para este modelo virar padrão:

1. o aceite completo nesse modo (em andamento);
2. parar e rodar de novo no mesmo processo do Core: hoje o QEMU de dentro não termina, e a segunda partida cai para o processo
   separado;
3. os logs do QEMU (`[LasecSimul]`, falhas) no painel do MCU: hoje vão para o stderr do Core;
4. vários MCUs no mesmo Core (cada um com o seu estado global): exige uma biblioteca sem dependências compartilhadas com estado
   (glib estática) carregada sob nomes distintos, ou o estado do QEMU por instância;
5. a biblioteca do ESP32 (`lqemu-xtensa.dll`) e a medição nele;
6. a biblioteca autocontida: a compilação oficial já é enxuta (glib, gcrypt, slirp, winpthread e zlib), mas a glib de uma DLL é a do
   processo, e com ela o contexto principal da glib, onde o QEMU pendura o laço principal dele: duas cópias carregadas a dividiriam;
7. a validação das licenças antes de distribuir a biblioteca ligada ao Core: feita abaixo, e ela **impede** distribuir este modelo
   como está.

### O primeiro aceite nesse modo [M]

`qemu.py test` com `LASECSIMUL_QEMU_INPROC=fiber`: 12 passos falharam, nenhum por diferença no que o firmware vê.

- **O ambiente vazava.** O Core punha `LASECSIMUL_INPROC_FIBER=1` no próprio ambiente (o `getenv` do QEMU lê o do processo), e todo QEMU
  aberto depois em processo separado o herdava: sem thread de vCPU, ele nunca andava. Daí a recarga (que caía para o processo separado),
  as duas placas STM32 na mesma sessão (0,00 s simulados em 127 s) e o ESP32 na sessão com todos os chips. Corrigido: o modo fibra é uma
  função da biblioteca (`lqemu_set_fiber`), e as variáveis que o Core põe para o QEMU de dentro não passam aos processos que abre
  depois (`buildLaunchEnvironment`).
- **Parar não parava.** O QEMU de dentro continuava vivo, preso aos mesmos objetos, depois de a placa parar. Corrigido:
  `lqemu_shutdown` marca a vCPU (uma fibra parada num ponto de devolução, sem a BQL) como parada e pede o desligamento; o laço
  principal termina e `lqemu_main` volta. `QemuProcessManager::Inproc::stop` espera a fibra devolver a vez antes.
- **O log não chegava ao painel.** O teste de lockup procura o aviso do QEMU no log do MCU. Corrigido: na biblioteca
  (`LQEMU_LIBRARY`), o `stderr` do QEMU é um pipe só dele (`lqemu_log_pipe`), que o Core lê.
- **Ruído do próprio aceite.** Os testes em C++ não tinham sido recompilados (tentaram a biblioteca do ESP32, que não existe), e a
  pasta de rascunho não tinha os testes de modelos. A próxima rodada usa o Core inteiro recompilado e uma cópia da compilação oficial
  (`build/qemu/windows/dist-fibra`) com a biblioteca ao lado.

Cada partida dentro do Core carrega um módulo novo: a primeira, o arquivo; as seguintes, uma cópia dele com outro nome. O estado
global do QEMU é do módulo, e a biblioteca autocontida (`lqemu_abi() & 1`, compilada com `--static` e `LQEMU_LIBRARY`) leva a sua
glib. Sem ela, só uma partida por processo fica dentro do Core. O módulo de uma partida que terminou fica carregado, porque o QEMU deixa
a thread do RCU viva. Isso é um vazamento por recarga, ainda a medir.

### Validação das licenças da biblioteca [M]

Pedida antes de ligar o QEMU ao Core. Método: a biblioteca autocontida religada com `-Wl,-Map`; do mapa saem os objetos que de
fato entraram (os passados diretamente e os membros puxados dos arquivos `.a`); de cada objeto, o fonte; de cada fonte, a frase de
licença do cabeçalho (o SPDX quando há). Scripts no rascunho (`p5/licencas2.py`).

| Licença efetiva | Fontes do QEMU ligados |
|---|---|
| GPL-2.0-or-later (cabeçalho ou SPDX) | 210 |
| MIT / BSD (o TCG quase todo) | 139 |
| LGPL (2.0/2.1, "or later" ou não) | 135 |
| sem licença no arquivo (pelo `LICENSE` do QEMU: GPL-2.0-or-later) | 28 |
| "versão 2 ou 3" (`block/throttle*.c`, `ui/util.c`...) | 6 |
| **GPL-2.0-only** | **36** |

Os GPL-2.0-only: 9 dizem só "versão 2" (`util/bitmap.c`, `system/runstate-action.c`, `target/arm/tcg/neon_helper.c`,
`hw/nvram/eeprom_at24c.c`, `nbd/{client,common,server}.c`, `ebpf/ebpf_rss-stub.c`, `hw/mem/cxl_type3_stubs.c`); 27 trazem a
cláusula "Contributions after 2012-01-13 ... version 2 or later", o que deixa o que veio antes só na versão 2 — entre eles
`system/memory.c` (a API de memória), `hw/ssi/ssi.c` (o barramento SPI), `util/aio-win32.c` (o laço de eventos), `util/iov.c`,
`util/notify.c`, `util/module.c`, `util/thread-pool.c`, `util/qemu-sockets.c`, e a migração, o monitor e os comandos HMP/QMP. O
próprio `LICENSE` do QEMU: "The QEMU emulator as a whole is released under the GNU General Public License, version 2". As
bibliotecas de terceiros ligadas (glib, pcre2, libintl, libiconv, libffi, pixman, zlib, libslirp, libfdt, winpthread) são
LGPL/MIT/BSD/zlib, compatíveis.

**Conclusão (registro de engenharia, não parecer jurídico):** o Core é GPL-3.0-or-later e já incorpora código GPL-3.0-or-later de
terceiros (`LICENSE-POLICY.md`: os ports do OpenPLC e do STruCpp), então não pode ser GPL-2.0-only. Uma biblioteca carregada no
processo dele forma um só programa com ele, e GPL-2.0-only com GPL-3.0 não se combinam. **O modelo P5, como está, serve para
desenvolvimento e medição, não para distribuição.** O processo separado (dois programas que conversam por memória compartilhada) é o
arranjo de hoje e não muda.

Caminhos para distribuir o ganho medido:

1. **menos sincronizações, no processo separado**: o custo vem de 20 a 41 mil sincronizações por segundo; o motor de sinais (a UART
   em bytes, o I2C em transações, as bordas de GPIO em lotes) as corta sem tocar na licença;
2. **a biblioteca sem nenhum fonte GPL-2.0-only**: sair da migração, do monitor, do NBD e dos comandos HMP/QMP numa compilação própria,
   e substituir os centrais (`memory.c`, `ssi.c`, o laço de eventos, `iov.c`, `bitmap.c`, `neon_helper.c` — o Cortex-M não tem NEON).
   É a alternativa B do documento 84 (trocar a infraestrutura dentro do fork) e coincide com as etapas 8 e 9;
3. permissão dos detentores dos direitos: fora de alcance prático.

### O segundo aceite e a recarga [M]

`qemu.py test` com o modo fibra, o Core inteiro recompilado e a biblioteca autocontida ao lado da compilação oficial
(`build/qemu/windows/dist-fibra`): modelos, transporte 5/5, partida, reinício (0 de 25 falhas), bateria do ESP32, atalhos, placas
ESP32, depurador do STM32 e todos os chips na mesma sessão passaram. Falharam os três passos que recarregam uma placa STM32 dentro do
Core: o Core caía na recarga. `LASECSIMUL_LQEMU_TRACE=1` mostrou a causa: **a segunda partida recebeu o mesmo módulo da primeira**.
O carregador do Windows reconhece um vínculo (`CreateHardLink`) como o arquivo já carregado e devolve o módulo antigo, e o segundo
`lqemu_main` rodava sobre o estado global da primeira partida. Com uma cópia de verdade, os três passos passam (placa STM32, firmware
HAL e duas placas STM32 na mesma sessão: "tudo certo"). Falta repetir o aceite inteiro.

A recarga dentro do Core tem um custo de memória (`p5/reload-leak.mjs`: 10 recargas do mesmo firmware no mesmo Core):

| Recarga | Dentro do Core: privada do Core | Processo separado: Core + QEMU |
|---|---|---|
| 0 | 158 MB (26 MB residentes) | 11 + 150 MB |
| 5 | 875 MB (77 MB residentes) | 11 + 150 MB |
| 10 | 1.593 MB (127 MB residentes) | 11 + 149 MB |

Cada partida deixa o módulo anterior carregado, com ~143 MB reservados (~10 MB residentes): o QEMU não se descarrega (a thread do
RCU fica viva, e o QEMU não devolve a memória do chip nem o buffer do TCG). Para o modelo ir além de ferramenta de medição, além da
licença, ele precisaria de um desligamento completo (encerrar as threads do QEMU e `FreeLibrary`).

### Os cabeçalhos também contam [M]

Os cabeçalhos entram na biblioteca (estruturas, macros, funções `inline`). `ninja -t deps` dá os 671 cabeçalhos do QEMU que os objetos
ligados incluem (`p5/cabecalhos.py`): **53 efetivamente GPL-2.0-only**, entre eles `include/exec/memory.h` (143 objetos),
`include/qemu/module.h` (500 objetos), `include/qemu/notify.h`, `include/qemu/processor.h`, `include/block/aio.h`,
`include/qemu/iov.h`, `include/hw/registerfields.h` (as macros de registradores dos modelos de periféricos) e
`include/exec/address-spaces.h`; o resto é da migração, do monitor, de bloco/NBD, virtio, CXL, PCI, spice e afins.

Refazer como GPL-3.0-or-later e integrar é possível: o resto do que entra é "or later", LGPL, MIT ou BSD, e pode seguir sob a GPL-3.0.
O tamanho real: uma compilação só para MCU (sem migração, monitor, bloco, PCI, virtio...) tira a maior parte; sobram para reescrever o
subsistema de memória (`memory.c`, `memory.h`, `address-spaces.h`), o laço de eventos (`aio-win32.c`, `aio.h`, `thread-pool`),
`module`, `notify`, `iov`, `bitmap`, os campos de registradores, o SSI, os sockets do GDB e `runstate-action` (o `neon_helper.c` sai,
pois o Cortex-M não tem NEON). A reescrita precisa ser independente do texto antigo (a mesma interface, outra expressão); revisar com
alguém qualificado antes de distribuir. Coincide com as etapas 8 e 9.

### O piso da troca entre processos [M]

`sync_bench` com memória compartilhada entre dois processos (mediana de 5 lotes de 20 mil idas e voltas):

| Forma | µs |
|---|---|
| girando na memória compartilhada | 0,059 (igual a duas threads: a fronteira não custa) |
| Events, os dois lados presos ao mesmo núcleo lógico | **3,27** |
| Events, sem fixar (o vNext-B de hoje) | 7,35 |
| Events, núcleos físicos diferentes | 7,88 |

O alerta por ID de thread (`NtAlertThreadByThreadId`, o que o `WaitOnAddress` usa) não atravessa processos: o lado que esperava nunca
acordou. Sem girar, o piso entre processos é ~3,3 µs (os dois no mesmo núcleo, onde acordar o outro vira uma troca de contexto local),
metade do de hoje e 30 vezes o da fibra.

## Sincronizar menos: o mapa de ligações (a partir de 2026-12-17)

A decisão: o ganho do QEMU dentro do Core não pode ser distribuído (licenças), então ele vem de sincronizar menos, com o QEMU em
processo separado. O QEMU para e pede confirmação ao Core em cada escrita porque não sabe se aquilo pode voltar ao firmware. Com um
**mapa de ligações** de cada saída, calculado pelo Core a partir do circuito, a confirmação deixa de ser necessária. Três casos:

- **A. não volta** (solto, LED, analisador, display, terminal): a escrita não espera nada;
- **B. volta direto a outra entrada do mesmo MCU por fio ideal** (TX→RX, pino→pino com EXTI): o QEMU resolve sozinho, no instante
  exato, e o Core recebe as bordas e os bytes depois, só para desenhar e medir;
- **C. passa pelo circuito**: espera limitada ao atraso real do caminho.

### O diagnóstico [M]

Rastreio novo no Core (`[LOCKSTEP_CORE] horizonte por:`, com `LASECSIMUL_LOCKSTEP_TRACE=1`) e no QEMU (`[HOLD]`,
`LASECSIMUL_HOLD_LOG=N`). No laço TX→RX do `bench-uart`, todos os horizontes vêm do despertar rígido da USART, duas paradas por byte:
a primeira 26–83 ns antes do fim do quadro, porque o QEMU limita o próprio avanço a cada escrita publicada a `agora + reaction_ns()`
(`vnext_lockstep_wrote`): um valor só para o chip, o quadro mais curto entre as USARTs com recepção ligada, ou 1 ms. A regra vale para
**toda** escrita (GPIO, SPI, timers, UART), e só imprimir já custava uma parada por byte:

| UART só transmitindo, tempo real (`uart-exato-m4`) | Paradas/s | Core + QEMU |
|---|---|---|
| nada ligado no TX | 12.603 | 38 % |
| analisador no TX | 12.226 | 150 % |
| TX ligado ao RX | 23.628 | 163 % |

### O teste diferencial [M]

`engine/benchmarks/firmware/stm32/uart_exato.c` carimba com o DWT->CYCCNT o instante em que o firmware vê cada byte, e a cada 1.000
bytes imprime soma, mínimo, máximo e um hash dos intervalos (`engine/benchmarks/lib/stm32-exato.mjs` coleta as linhas, a `rate 0`).
Duas versões que entregam os bytes nos mesmos instantes do chip dão as mesmas linhas. Modos: 1 fluxo contínuo, 2 um byte por vez com
pausas, 3 recepção por interrupção, 4 só transmite.

Dois achados dele:

- **o prazo por escrita da USART sozinho muda o tempo**: com o limite de uma escrita no DR levado ao fim do quadro dela, bytes do laço
  chegaram até 1 bit atrasados (13.134–16.067 ciclos entre chegadas contra 14.593–14.606). Rejeitado. A explicação que dei [H]: o Core
  publica entre quadros o limite "fim do último + 11 bits" (`usartGuestDueNs`, `rxRecent`), e o próximo quadro pode terminar antes; a
  parada antecipada do QEMU esconderia isso no laço. Entre duas placas (abaixo) a entrega é exata, então a hipótese não está provada;
- **não determinação da própria referência**: no modo 2, 1 de 3 rodadas do QEMU de hoje deu outro resultado (`a9b96c08…` contra
  `b8f6611f…` das outras). A investigar: determinismo é meta.

### Fase A: as saídas quietas [M]

- Core (`SimulationSession::mcuPinFeedsBackUnlocked`): percorre o circuito a partir do nó do pino, atravessando qualquer componente,
  parando no terra, nos trilhos e nos instrumentos que só olham o pino (`samplesWires`); volta se chegar a um pino de MCU. Na dúvida,
  volta.
- ABI de adaptador 3.12, `set_pin_feeds_back`. O adaptador do STM32 põe no retrato (`get_guest_inputs`) a palavra 14 (as linhas das
  portas A–D que não voltam e sem EXTI no número do pino) e a 15 (as USARTs e os timers com todas as saídas assim, e a máscara de EXTI
  usada), calculadas só quando o roteamento, as EXTI ou o circuito mudam. Recalcular a cada pedido do retrato derrubava o laço para
  0,6x: o retrato é pedido a cada evento.
- QEMU (`quiet_write` da máquina STM32): uma escrita no ODR que só move linhas quietas (o modelo do GPIO chama o vNext-B antes de
  atualizar o ODR, então `velho ^ novo` dá os bits), no DR de uma USART quieta, ou num timer quieto, não limita o QEMU nem o para. O
  retrato continua deixando de ser exato (uma leitura do pino sincroniza). Só vale com o retrato feito depois da última escrita que
  mudou o roteamento dos pinos, e com a mesma máscara de EXTI que o QEMU tem agora.

| | Referência | Fase A |
|---|---|---|
| exatidão nos laços (modos 1, 2 e 3, 15 blocos) | — | hashes idênticos |
| só transmitindo, nada ligado | 12.603 paradas/s, 38 % | **398 paradas/s, 19 %** |
| só transmitindo, analisador no TX | 12.226 paradas/s, 150 % | **404 paradas/s, 81 %** |
| laço TX→RX | 23.628 paradas/s | igual (fase B) |
| ciclos medidos pelo firmware no modo 4 | — | idênticos nas três montagens |

Teste da placa STM32 com o QEMU candidato (autoteste, HAL, duas placas): tudo certo. O Core novo contra a cópia de referência dele, na
mesma hora e na mesma montagem: 78–80 % cada, sem regressão.

O lado do QEMU está no rascunho (ramo `lqemu-etapa4`); vai aos patches oficiais com a fase A do ESP32, para uma compilação e um aceite
só.

### Fase A, segunda parte: eventos quietos [M]

Com uma interrupção de pino armada (um botão com `attachInterrupt`) o QEMU parava a cada escrita (`irq_armed`), e o Core punha o
horizonte no próximo evento de qualquer tipo, inclusive o fim de cada quadro de uma USART cujo TX não volta a lugar nenhum. A escrita
quieta já dispensava a parada; faltava o horizonte. Agora:

- a fila de eventos tem a classe `LockstepSync::Quiet` (suave, sem caminho a entrada de MCU nenhuma), com um heap dos eventos
  "audíveis" (`EventQueue::nextLoudTimeNs`, `Scheduler::nextLoudEventSnapshotNs`);
- ABI 3.12 `get_quiet_modules`: de cada módulo, se o despertar dele só move saídas que não voltam; o `McuComponent` arma o despertar
  suave de um módulo quieto como `Quiet`;
- com interrupção armada, o horizonte é o próximo evento audível; o horizonte de leitura continua sendo o próximo evento de qualquer
  tipo (ler o próprio pino continua exato).

| `uart-exato-m5`: só transmitindo, EXTI0 armada num pino solto | Paradas/s | Core + QEMU |
|---|---|---|
| referência | 12.900 (por escrita) | 33 % |
| fase A | **421** | **12 %** |

Ciclos medidos pelo firmware idênticos; exatidão nos laços (modos 1–3) idêntica com o Core novo. O teste da placa achou um erro meu que
o teste diferencial da UART não acharia: nas rotas dos timers, o índice é `timer × 4 + canal` (`timChannel`), e eu o usava como o
número do timer; um timer com um canal num fio de volta podia passar por quieto, e três verificações de timer falharam (PWM medido,
pulso único, WFE), com os dois QEMUs. Corrigido; autoteste, HAL e duas placas: tudo certo. A placa ESP32 com o Core novo: tudo certo.

### Fase A no ESP32 [M]

O retrato do ESP32 já usava as 16 palavras (o toque capacitivo ocupa as três últimas): o vNext-B foi a 1.6, com o retrato de 256
bytes. Os primeiros 128 ficam onde estavam; o QEMU lê o resto só de um Core 1.6 (`LSDN_GUEST_SNAPSHOT_WORDS` = 32; o limite das
palavras empurradas, `LSDN_GUEST_WORDS`, segue 16, pois muda o tamanho de `LsdnGuestInterface`). O adaptador do ESP32 põe nas
palavras 16 (os pads que não voltam e sem interrupção de GPIO armada), 17 (as UARTs com o TX todo quieto, e LEDC, RMT e MCPWM) e 18 (a
máscara de pads armados usada). O QEMU (`esp_quiet_write`) trata como quieta a escrita no GPIO_OUT/OUT1 que só move pads quietos (o
modelo publica W1TS e W1TC como o GPIO_OUT completo, antes de atualizar o registrador: `velho ^ novo`). A UART do ESP32 já sai em
escritas adiadas, que não param o QEMU. O despertar quieto vale só para as UARTs: o LEDC, o RMT e a MCPWM têm interrupções que o Core
modela, e um despertar deles pode chegar ao firmware sem passar por pino nenhum.

Firmwares novos em `engine/benchmarks/firmware/esp32-uart` (PlatformIO): `imprime`, `imprime-botao`, `pisca-botao` (LED a 10 kHz com
um `attachInterrupt` num pino solto) e `pisca`; `engine/benchmarks/lib/esp32-exato.mjs` coleta as linhas `[V]` (voltas do laço por
segundo de tempo do chip).

| ESP32, tempo real | Referência (Core antigo) | Referência (Core novo) | Fase A |
|---|---|---|---|
| imprimindo com o botão armado | 12.947 paradas/s, 36 % | 301 paradas/s, 8 % | 309 paradas/s, 10 % |
| LED a 10 kHz com o botão armado | 20.614 paradas/s, 115 % | 20.432, 113 % | **365 paradas/s, 58 %** |

O primeiro caso já cai com o Core novo (o horizonte sem os despertares quietos das UARTs); o segundo pede a escrita quieta no QEMU.

Exatidão a `rate 0`: no `pisca` (sem o botão, o mesmo padrão de paradas nas duas versões) as linhas são idênticas e repetem. No
`pisca-botao`, a referência repete três vezes e o candidato troca um 19.599 por um 19.600 entre dois segundos (o total igual). O
motivo é do ESP32 de dois núcleos: o QEMU os intercala em fatias, e cada parada corta a fatia; mudar onde se para desloca o
intercalamento em uma volta do laço. Isso já acontece hoje sempre que o circuito muda as paradas (ligar um analisador, armar uma
interrupção). **Fica para a etapa 6 (sincronização de vários núcleos): o intercalamento precisa ser fixo no tempo virtual, não
depender de onde o Core para o QEMU.** No STM32 (um núcleo) tudo saiu idêntico. No `imprime` a própria referência não repete de
uma rodada para outra (173 a 176 linhas por segundo): outra não determinação do ESP32 a investigar.

Funcionais com o Core novo e os dois QEMUs candidatos: placas ESP32, ESP32-S3, S3 OTG, duas S3, os três chips juntos (tudo certo),
bateria de firmwares do ESP32 30/30; STM32 autoteste, HAL e duas placas (tudo certo), exatidão da UART do STM32 idêntica.

### A fase A dentro do Core (modo fibra) [M]

A lógica de parar é a mesma nos dois arranjos (o vNext-B do QEMU e o horizonte do Core): dentro do Core as paradas continuam. A
biblioteca religada com a fase A (`build/qemu/windows/dist-fibra2`) contra a de antes (`dist-fibra`), `uart-exato`, tempo real:

| Só imprimindo | Fibra sem a fase A | Fibra com a fase A |
|---|---|---|
| nada no TX (`m4`) | 12.658 paradas/s, 19 % | 397 paradas/s, 13 % |
| EXTI armada (`m5`) | 13.638 paradas/s, 11 % | 399 paradas/s, 13 % |

Ciclos idênticos. Na fibra cada parada custa pouco, e só imprimindo ela sozinha já leva quase todo o ganho; a fase A soma pouco
(19 → 13 % num caso, dentro do ruído no outro). O que a fibra não tira é o trabalho do Core em cada parada (resolver o circuito, as
bordas de um instrumento, o laço TX→RX): no laço da UART ela ainda gastava 66 %. É onde as fases B e C cortam, nos dois arranjos.

### A fase A no QEMU oficial

Os patches exportados de uma árvore limpa (o fonte da etapa 3 com só as mudanças da fase A, num `git worktree` do rascunho; nada do
QEMU dentro do Core): `01-vnext-b-transport`, `06-esp-peripherals` e `12-stm32f405`; fonte final `430f97cd…`. Compilação oficial
(`npm run build:qemu:windows`, 11 min) e `qemu.py test`: **tudo passou** (reinício 0 de 25, bateria do ESP32 30/30, placas e
depurador). Promovido no ramo `lqemu` (xtensa `97abf872…`; o anterior, `b7a9b725…`, volta com `qemu.py rollback`).

### Duas placas: a UART entre MCUs é exata [M]

`stm32-exato2.mjs`: a placa A só transmite (`uart-exato-m4`, PA2) e a B só recebe e carimba (`uart-exato-m6`, PA3), a `rate 0`.
Primeiro achado foi do firmware: B imprimia a linha `[V]` (~7 ms pela USART1) enquanto A seguia transmitindo, e o primeiro byte lido
depois era velho (um intervalo "fora do lugar" por bloco, `min` 11.888–12.231 ciclos, igual na v0.0.136 com o Core e o QEMU dela).
Com B guardando os blocos e imprimindo no fim:

| | Hashes dos 5 blocos | min / max (ciclos) | fora do lugar |
|---|---|---|---|
| normal | `255d97ae fc71b8df c87e11a0 0f630e6c ba4dc4f7` | 14.596 / 14.602 | 0 |
| normal, de novo | idênticos | idênticos | 0 |
| todo evento rígido (`LASECSIMUL_LOCKSTEP_SOFT=0`) | idênticos | idênticos | 0 |

A entrega entre placas é exata e repete. Fica um ponto que já existia na v0.0.136: com o firmware antigo (B perdendo bytes por estouro
enquanto imprime), duas rodadas iguais deram hashes diferentes. A investigar com o determinismo (etapa 6), junto do `imprime` do ESP32
e do intercalamento dos dois núcleos.

## Fase C: o adiantamento entre placas pelo atraso real do caminho [M]

Duas placas STM32 conversando por UART a 115200 não chegavam ao tempo real (0,73–0,79x, ~335 %, 42 mil paradas por segundo na placa
que recebe). A causa: cada MCU de um grupo ligado só anda `kLockstepPeerLookaheadNs` = 10 µs à frente do mais lento dos outros, "o
maior atraso com que um sinal entre dois MCUs pode chegar". Mas um byte de UART leva um quadro para chegar ao firmware da outra placa.

- Core (`SimulationSession::mcuPinReachesUnlocked`, a mesma busca da fase A com `otherMcuOnly`): para cada pino, se um pino de **outro**
  MCU chega a ele pelo circuito. A busca agora segue também os fios de sinal entre blocos, e um túnel de sinal conta como caminho (a da
  fase A não os via: um pino → bloco que lê a tensão → fio de sinal → fonte controlada → entrada de outro MCU passava por quieto).
- ABI 3.12 `set_pin_peer_reachable` e `get_peer_lookahead_ns`: o adaptador devolve o menor tempo entre outro MCU mudar um desses pinos e
  o firmware ver sem pedir (sem ler um registrador, que sincroniza): o RX de uma USART (ou o TX em meio duplex), o fim do primeiro
  quadro; uma EXTI armada, captura de timer, ETR/BKIN, SPI escravo, MISO, I2C, e no ESP32 qualquer sinal de entrada da matriz que não
  seja RX de UART: 0; nada disso: sem limite.
- `McuComponent::publishLockstepTime`: sem limite, sem teto pelos outros; com o tempo de um quadro, o teto é **o instante do Core** mais
  esse tempo; com 0, a folga de sempre (10 µs sobre os outros).

A âncora no instante do Core foi achada pelo teste diferencial: ancorado no que os outros provaram, 999 de cada 1.000 bytes chegavam
±1 bit fora do lugar. A placa que transmite anda muito à frente (nada a limita), e o início do próximo quadro dela, já no passado
dela, ainda não foi processado pelo Core; o quadro que a outra ainda não viu começa, no mais cedo, onde o Core está.

| Duas placas, UART A→B a 115200, tempo real, mesma hora | Core de referência | Fase C |
|---|---|---|
| ritmo | 0,734x, 0,744x | **1,021x, 1,027x, 1,057x** (uma rodada: 0,769x) |
| Core + QEMUs | ~335 % | **~206–253 %** |
| paradas/s da placa B | ~42.500 | **~22.000** |
| exatidão a `rate 0` | hashes `255d97ae…` | idênticos, 0 fora do lugar |

Laços de uma placa (modos 1 e 3) idênticos; placas STM32, duas STM32, HAL, ESP32, duas S3 e os três chips juntos: tudo certo; ctest
163/163. As ~22 mil paradas restantes são duas por byte, como no laço; tirá-las pede entregar o byte com o instante marcado.

### A interrupção entre placas: não determinística, já antes [M]

Modos 7 e 8 do `uart_exato` (A vira o PA2 como GPIO a intervalos pseudoaleatórios; B carimba cada borda numa EXTI no PA3). Nenhuma
configuração repete de uma rodada para outra: o Core de referência, o atual, e até `LASECSIMUL_LOCKSTEP_SOFT=0`. Duas tentativas que
não resolveram e foram desfeitas: folga zero quando só um lado vê na hora (dois dos cinco blocos passaram a repetir); e limitar os
outros ao que este já drenou dos anéis para o Scheduler (nada repetiu, e ficou mais lento). A causa ainda não está achada: fica para a
etapa 6, com a não determinação do ESP32 (dois núcleos, `imprime`) e a do estouro de UART.

## A entrega do byte, parte 1: o transmissor deixa de esperar [M]

Nas duas placas, depois da fase C, o transmissor A parava 11.351 vezes por segundo (uma por byte) e o receptor B 22.743 (duas). As de
A vinham do limite por escrita da fase A: o TX de A chega a um pino de outro MCU, e a escrita não contava como quieta. Mas a escrita
só precisa limitar o próprio MCU se o pino chegar de volta a uma entrada **dele**: a resposta de outro MCU (B recebe, reage, manda de
volta) já passa pelo teto da fase C, que segura A no instante do Core mais o atraso do caminho. O despertar quieto do Core continua
pedindo que o pino não chegue a MCU nenhum (é o horizonte de quem tem interrupção armada).

`set_pin_feeds_back` passa dois bits: 0, chega a outro pino deste MCU; 1, a um pino de outro. A busca do Core
(`mcuPinReachesUnlocked`, `McuReach::Any/Other/Self`) não atravessa MCU nenhum. Os adaptadores calculam as palavras do retrato (as
escritas quietas, no QEMU) só com o bit 0, e os módulos quietos com os dois.

| Duas placas, UART a 115200, tempo real | Fase C | Parte 1 |
|---|---|---|
| paradas/s de A (transmite) | 11.351 | **~420** |
| paradas/s de B (recebe) | 22.743 | ~24.500 |
| Core + QEMUs | ~207 % | **182–210 %** |

Exatidão entre placas e nos laços de uma placa idêntica; placas STM32, duas STM32, ESP32, duas S3 e os três chips: tudo certo.


## A entrega do byte, parte 2: retomada e aceite pendente

Retomada em 2026-12-17, a partir do commit `a7afd1946`. Havia mudanças locais ainda sem commit no Core e no adaptador STM32,
e uma alteração de `system/vnext_b.c` só no rascunho `q9/src`. O código prevê o quadro a partir do TX e envia o byte ao QEMU
receptor com o instante virtual da amostra do stop (C2A 13, transporte 1.7). As bordas continuam no circuito para conferir a previsão.

O primeiro diferencial (`engine/benchmarks/results/2026-12-17-uart-timed-differential.json`) falhou em uma das três rodadas do
candidato. Soma, mínimo e máximo dos intervalos coincidiam. A investigação posterior, com rastreios separados por rodada,
encontrou um deslocamento constante de **14.250 ns em todos os primeiros 5.000 bytes** nas rodadas divergentes. O teste também
abria as placas com a simulação andando, deixando as origens dos relógios dependentes da partida dos processos; isso motivou
a correção da preparação. Não ficou provado que essa era a única causa: a campanha em fibra abaixo ainda varia mesmo com a
partida nativa no tempo zero. A diferença de até 6 ns na execução de um timer, observada antes, não explicava o deslocamento inteiro.

Corrigido o teste: `run`, `pause`, carregar A e B com o mesmo relógio do Core, então `run`. Com essa partida alinhada,
**sete rodadas intercaladas de cada modo deram linhas idênticas**, inclusive os hashes. Resultado:
`engine/benchmarks/results/2026-12-17-uart-timed-aligned.json`.

Correções da retomada:

- ABI dos novos slots de UART separada em **3.13**, com checagem no proxy: um adaptador 3.12 termina antes desses campos;
- ativação **explícita**, `LASECSIMUL_UART_LINK=1`, até completar o aceite;
- filas de previsão limitadas a 128 entradas; sem espaço, o quadro continua pelas bordas;
- patch do QEMU preservado em `engine/integration/uart-timed/qemu-uart-rx-at.patch`, com instruções e limitações no README;
- teste do decodificador cobre 96 combinações de formato/dados, inversão, instante do stop, ausência de duplicação,
  quadro inválido, fila cheia e receptor ocupado.

Validação: Core Release e adaptadores recompilados; `mcu_adapter_components` passou; duas placas STM32 passaram tanto com
QEMU oficial e configuração padrão quanto com QEMU candidato e entrega antecipada ligada. Nenhum ganho de desempenho desta
parte foi aceito e nenhum QEMU foi promovido. **Ainda experimental**: faltam mudanças de formato/roteamento durante o quadro,
reset, contenção no fio e pressão nas filas antes de habilitar este caminho por padrão.

## Continuação: a biblioteca dentro do Core é o destino

Reafirmado pelo usuário na retomada: o objetivo é o LQEMU executado dentro do Core, substituindo a infraestrutura incompatível.
O caminho 1 da seção de licenças (sincronizar menos entre processos) entrega ganhos intermediários; não substitui o caminho 2
(biblioteca sem fontes/cabeçalhos GPL-2.0-only). O inventário de substituições está em
[`engine/integration/inproc/REPLACEMENTS.md`](../engine/integration/inproc/REPLACEMENTS.md).

### Descritor do STM32F405: base da etapa 5 [C]

`cortex-m4f.xml` → `stm32.xml` → `stm32f4.xml` → `stm32f405.xml`, esquema XSD, compilador Python sem dependências e leitor C11
da imagem binária. Herança substitui itens pelo nome; remoções e referências são validadas. A imagem contém 6 regiões de memória,
5 clocks, 47 periféricos, 61 ligações de IRQ, 92 alternativas de DMA, os 52 pinos do adaptador e 163 rotas (AF, ADC e reset).
Os dados vêm da máquina e do adaptador atuais, com hashes das fontes e teste de reprodução.

O leitor rejeita truncamento, seções sobrepostas, referências fora das tabelas, ciclos de clock, aliases inválidos e mapas de
endereços conflitantes. Não há XML durante a execução. **Etapa ainda incompleta**: faltam importar o inventário de registradores
do SVD, conferir a propriedade de cada endereço e instanciar os comportamentos das IPs. O F401 vem no aceite da etapa 11.

### Tempo e eventos próprios: base da etapa 6 [C]

`engine/core/{include/lqemu,src}/{time,events}`: tempo inteiro em ps com resto racional por clock, orçamento que não atravessa o
evento, e heap 4-ário com índice no evento. Sem alocação ou trava ao agendar/despachar; ordem por instante, prioridade e sequência.
Os testes comparam 20 mil operações da fila com um modelo linear independente, cobrem cancelamento/reagendamento, eventos
simultâneos, sequência esgotada, reagendamento no próprio callback e limite para laços de tempo zero. Conversões de clock cobrem
44,1 kHz, 168 MHz, frequência não divisível e 100 dias, incluindo produtos intermediários maiores que 64 bits.

### Memória/MMIO próprios: base da etapa 8 [C]

`engine/core/{include/lqemu,src}/memory`: mapa esparso por páginas, RAM/flash diretas, aliases, MMIO por endereço, registradores
com máscaras e W1C/W1S/RC, acessos parciais, permissões e bit-band. Uma escrita bit-band chega como escrita mascarada; não faz
leitura de registrador com possíveis efeitos colaterais. O teste conduz MMIO pela CPU de conformidade e confere o ciclo e o pedido
de saída. Não inclui código ou cabeçalhos do QEMU.

**Limite comum às bases das etapas 6 e 8:** os testes MSVC e GCC passam, mas a ligação ao TCG real e ao Core ainda falta.
`system/memory.c`, seus cabeçalhos e o laço antigo continuam dentro da DLL P5. A nova implementação não torna essa DLL apta a
distribuição por si só. O aceite final exige a ligação nova, nova auditoria, firmwares reais, GDB, recarga e os benchmarks.

### Registro de inicializadores próprio ligado na DLL [C, M]

Primeira substituição integrada de um dos grupos centrais da auditoria: `engine/core/src/init_registry.c`, mais a camada
`engine/integration/qemu-static/{module.c,include/qemu/module.h}`. Implementação nova, API própria no motor, sem usar a implementação
antiga. O perfil é estático: configurações com módulos DSO são recusadas. O armazenamento pertence à instância da biblioteca;
fases executam os callbacks em ordem de registro, uma vez. Capacidade excedida e reentrada incorreta produzem erro explícito.

Compilação em worktree isolada do QEMU (`q9/src-module`, base `dcf4e8ddc0`), `ninja -j6 -l24`, DLL autocontida em
`q9/out-module/lqemu-arm.dll`. O fonte de referência e os binários oficiais não foram alterados. A DLL carregada registrou
**216 inicializadores**. O inventário usa mapa do ligador, `compile_commands.json` e `ninja -t deps`: o objeto ligado de
`util/module.c` e o cabeçalho `include/qemu/module.h` correspondem aos arquivos próprios GPL-3.0-or-later; o cabeçalho entrou em
**500 objetos**. Não havia entradas mais recentes que seus objetos. O recurso `version.rc_version.o` ficou explicitamente sem
origem no banco de compilação; o inventário é evidência da substituição, não um aceite geral das licenças.

Autoteste STM32, HAL, recarga e sessão com duas placas passaram; o log confirma a fibra dentro do Core. Hoje só uma placa ativa
por vez usa a fibra, e a outra usa processo separado. O teste direto do QEMU sob GDB também passou. A evidência resumida está em
`engine/integration/qemu-static/results/2026-12-17-registry.json`.

#### Diferencial e preparação determinística

`stm32-library-diff.mjs` compara a DLL anterior (`dist-fibra2`) e a substituta, intercalando sete rodadas de cada versão nos modos
1, 2, 3 e duas placas (4→6). A coleta anterior aceitava a última linha `[V]` ainda incompleta; agora só conta linhas terminadas.
O `start` do IPC ganhou `startPaused`, opcional e falso por padrão: a worker já nasce pausada, em vez de receber `pause` depois de
ter começado a andar. Os testes exigem tempo zero antes e depois de carregar os firmwares e confirmam a criação da fibra no log.
Core Release e TypeScript recompilados; 12 testes de IPC do cliente e os 7 testes do `engine` passaram. O início normal da placa
também passou depois da mudança.

**O aceite completo continua rejeitado.** Na campanha com partidas verificadas em zero
(`engine/benchmarks/results/2026-12-17-static-module-paused-differential.json`), modos 1, 2 e 3 deram linhas idênticas nas sete
rodadas de ambas as versões. Duas placas deram duas variantes de hashes na própria referência e as mesmas duas na candidata.
Isso não satisfaz o determinismo exigido; não se trocou o critério por uma comparação de conjuntos. `verify_registry.py` recusa
emitir o aceite e a DLL não foi promovida. Campanhas anteriores foram preservadas nos resultados, inclusive as falhas da coleta.

### Relógio racional ligado ao TCG e correção da partida [C, M]

`engine/integration/qemu-static/stage_clock.py` liga a base própria de tempo à árvore de desenvolvimento, com hashes de entrada
e saída e recusa de alterações desconhecidas. Ativação experimental: `LASECSIMUL_LQEMU_CLOCK=rational`. Os clocks por CPU e
global, avanço por instruções executadas ou puladas, orçamento e restauração especulativa usam ps inteiros e resto racional.
Mudanças de RCC e dilatação atualizam a razão; projeções `double` permanecem para métricas e diagnósticos. A interface dos
timers antigos continua em ns; **a fila de eventos própria ainda não substituiu os timers do QEMU**.

O rastreamento opcional `LASECSIMUL_RX_TRACE` revelou a causa da variante de duas placas: antes da primeira instrução, com
`stopped=1`, o laço de E/S avançava o bias de tempo em 4,5 ms e depois 0,5 ms. Os primeiros 5 mil bytes chegavam exatamente 5 ms
mais tarde. Isso acontecia mesmo com o Core pausado em zero. A integração agora impede idle warp quando todas as CPUs estão
paradas; uma CPU retomada e em WFI continua elegível. A correção vale nos modos antigo e racional da árvore experimental.

Campanha `engine/benchmarks/results/2026-12-17-stopped-warp-fixed-differential.json`: 56 execuções, sete por modo de firmware e
relógio. Cada combinação foi repetível; duas placas produziram as mesmas cinco linhas nos dois relógios em todas as rodadas,
sem a variante de 5 ms. **O diferencial completo continua reprovado**: os casos 1, 2 e 3 diferem entre relógio antigo e racional
(inclusive um ciclo na soma do caso 3). Não se mudou o critério nem se promoveu a DLL. É necessário explicar a diferença de
amostragem/quantização e validar o comportamento antes do aceite do relógio racional.

Após a correção, autoteste STM32 com recarga, firmware HAL e regressões diretas de GDB passaram com relógio racional. Os sete
testes do motor passaram no MSVC; tempo/eventos também passou no GCC com `-Wall -Wextra -Werror`, incluindo razões equivalentes,
dilatação 1,5 e 64, avanço fracionário e orçamento estrito. Esses resultados não encerram as etapas 4 ou 6 nem removem as
dependências GPL-2.0-only restantes da DLL.

### Notificações próprias ligadas na DLL [C, M]

`engine/integration/qemu-static/{notify.c,include/qemu/notify.h}` substituem o fonte e o cabeçalho de notificações classificados
na auditoria. Implementação nova GPL-3.0-or-later, listas intrusivas sem alocação/travas internas, ordem inversa do registro,
remoção/liberação do próprio listener durante a chamada e interrupção no primeiro erro na família com retorno. O chamador
continua responsável por serialização e duração dos demais listeners. A versão instalada mantém o include de `qemu/queue.h`
(BSD), pois alguns chamadores dependem de suas macros por inclusão indireta; os testes independentes não precisam de QEMU.

`stage_notify.py` instala as fontes na worktree isolada, registra hashes e recusa modificações desconhecidas. Após recompilar
455 passos e ligar a DLL, o inventário de objetos/inclusões confirmou `util/notify.c` próprio e `include/qemu/notify.h` próprio
em **421 objetos**. Comparado ao inventário anterior, esses são os únicos fonte e cabeçalho com hashes alterados. O inventário
agora também lê o depfile do objeto extra `lqemu-dll.obj`; não havia entradas mais novas que os objetos nem dependências extras
ausentes. `version.rc_version.o` continua explicitamente sem origem no banco de compilação.

`engine/benchmarks/results/2026-12-17-notify-differential.json`: **56/56 execuções passaram**, sete rodadas de cada binário nos
casos 1, 2, 3 e duas placas, com início zero e fibra confirmados. A referência é a DLL preservada imediatamente antes da troca
das notificações, já com a correção de partida; os dois lados usam relógio antigo. Os hashes desse binário preservado coincidem
com os registrados na campanha anterior. Isso isola a substituição das notificações; não aprova o relógio racional nem substitui
o diferencial pendente contra a referência original para as demais alterações.

`verify_notify.py` cruzou os hashes instalados, o inventário e o binário testado e recompôs a igualdade das cinco linhas por
execução. Evidência do aceite deste componente: `engine/integration/qemu-static/results/2026-12-17-notify.json`. Nove testes do
motor passaram no MSVC; notificações também passaram no GCC C11 com `-Wall -Wextra -Werror`. A biblioteca como um todo continua
experimental: faltam as demais substituições, os gates das etapas e a liberação completa dos recursos na recarga.

Com essa DLL, o autoteste de duas placas com recarga, o firmware HAL sob relógio racional e as regressões diretas de GDB também
passaram. Os logs de Core confirmam criação da fibra e retorno de `lqemu_main` nas recargas. Os hashes dos logs e a evidência
funcional foram anexados ao resultado do componente; isso não demonstra liberação integral do módulo ou de seus recursos.

### Bitmap e spin hint próprios ligados na DLL [C, M]

`engine/core/{include/lqemu/bitmap.h,src/bitmap.c}` implementa bitsets por palavra, operações lógicas, busca alinhada, cópia de
intervalos, conversão LE e operações atômicas, sem alocações. `engine/integration/qemu-static/bitmap.c` atende aos chamadores
existentes; conserva inclusive o retorno de AND/ANDNOT sobre padding físico, como faz o cabeçalho existente. Esse cabeçalho é
LGPL-2.1-or-later e permanece. O fonte GPL-2.0-only `util/bitmap.c` foi substituído por uma montagem das duas implementações novas.
`include/qemu/processor.h` próprio usa intrínsecos/instruções de spin hint e barreira de compilador. Ambos são GPL-3.0-or-later.

O teste bit a bit cobre 1.500 configurações, tamanhos não múltiplos de palavra, máscaras, operações in-place, intervalos,
retornos, padding, alinhamentos e conversão LE. A comparação com o objeto antigo preservado exercita suas 21 funções e registra
explicitamente o defeito da limpeza não atômica em intervalos que atravessam palavras: ela reaproveita a máscara inicial na
última palavra e pode deixar bits finais intactos. Houve 1.131 casos observados desse defeito; o novo motor limpa o intervalo
inteiro, conforme o modelo. O único chamador atual dessa rotina no QEMU limpa um bit; todas as posições desse caso foram iguais.
Isso não altera o critério do diferencial de firmware, que continua exigindo linhas inteiras idênticas.

`stage_bitmap.py` instala os componentes e registra hashes. Dez testes do motor passaram no MSVC; bitmap passou no GCC C11
com `-Wall -Wextra -Werror`. Os dois testes originais de bitmap do QEMU passaram com o objeto novo, ligados em harness isolado
test/bitmap/bitops. A ligação padrão do alvo completo de testes nesse perfil P5 encontra dependências da indireção de logging;
não foi apresentada como aprovada. Evidência de contratos: `engine/integration/qemu-static/results/2026-12-17-bitmap-reference.json`.

Após recompilar e ligar a DLL, o inventário confirmou o fonte próprio e o cabeçalho `processor.h` próprio em **419 objetos**;
não havia entradas mais novas que os objetos nem depfiles extras ausentes. Comparado ao inventário anterior, só mudaram
`util/bitmap.c`, `include/qemu/processor.h` e o cabeçalho novo `include/lqemu/bitmap.h`. A referência preservada tem o mesmo hash
da DLL aprovada no passo anterior de notificações.

**56/56 execuções diferenciais passaram**, sete rodadas por versão nos casos 1, 2, 3 e duas placas, relógio antigo nos dois lados,
início zero e fibra confirmados. `verify_bitmap.py` conferiu fontes, inventário, contratos e a identidade da DLL testada.
Evidência: `engine/integration/qemu-static/results/2026-12-17-bitmap-processor.json`. Esse aceite é dos dois componentes no perfil
Windows com palavras de 32 bits; não encerra a etapa 4, não aprova a distribuição da biblioteca e não resolve o clock racional.

Com essa DLL passaram também duas placas com recarga, firmware HAL sob relógio racional e as regressões diretas de GDB. Os logs
confirmam criação da fibra e retorno de `lqemu_main` nas recargas; hashes e contagens foram anexados ao resultado do componente.

### Adaptador próprio de prontidão do Windows — 18/12/2026

`stage_aio.py` substitui `util/aio-win32.c` por implementação própria GPL-3.0-or-later. Cada socket usa um evento WinSock
próprio, a espera de handles usa GLib, e a remoção de handlers aguarda o fim dos visitantes. Um snapshot coerente preserva
o handle de despertar mesmo com registro concorrente. Leituras/escritas parciais mantêm a prontidão por nível, enquanto
sockets ociosos não fazem `select` em toda volta. O contrato `notify_me` e a entrega de BHs/timers permanecem compatíveis
com a infraestrutura assíncrona existente. O `prepare` de GSource deixa a consulta de notificadores para o poll do GLib,
preservando a ordem de limpeza de BHs; a falha do primeiro protótipo está em `2026-12-18-aio-candidate-gsource-prepare.json`.

A candidata passou os **27 testes básicos/GSource e os cinco concorrentes** da suíte original, incluindo timers,
notificadores, cancelamento/remoção de BHs e entrada de corrotinas de outra thread. Na referência, os cinco concorrentes
passaram, mas a suíte básica abortou no teste de timer após onze casos aprovados; isso foi preservado em
`engine/benchmarks/results/2026-12-18-aio-reference.json`, não contado como uma referência integralmente verde.
Não se conclui só dessa observação que a falha de timer da referência é invariável ou que todos os seus outros casos passam.

Os seis contratos do pool próprio passaram com o AIO novo. Sua campanha complementar também passou 21 vidas completas,
com 126 handles em todas as vinte amostras após aquecimento, callbacks reentrantes e timeout real de aposentadoria.
GDB com sockets reais e HAL com recarga passaram. O diferencial UART passou 56/56 execuções, nos quatro casos e sete
rodadas por binário. Inventário confirmou o fonte próprio ligado, sem entradas desatualizadas nem depfiles extras ausentes.
`verify_aio.py` cruzou fonte/staging, objeto dos testes, DLL e diferencial; evidência em
`engine/integration/qemu-static/results/2026-12-18-aio-win32.json`. Nenhum binário foi promovido.

O escopo é **apenas o fonte de prontidão do hospedeiro no Windows**: `block/aio.h`, `util/async.c`, BHs, corrotinas e demais
dependências ainda permanecem, assim como o descarregamento completo da instância. A fila virtual própria do MCU ainda
não substitui a antiga. Não há aceite de distribuição nem benchmark de desempenho deste adaptador. Para 1,00×–3,00×,
as esperas do hospedeiro continuam separadas dos timestamps virtuais; o fator de velocidade não altera os relógios de I/O.

### Sockets, fechamento nativo e custo do poll — 18/12/2026

`aio-socket-test.c` exercita TCP loopback real: leitura de um byte por callback, substituição do handler com dados ainda
pendentes, remoção do próprio handler e de um vizinho durante dispatch e 64 eventos de sockets mais o notificador do contexto.
O teste distingue descritores CRT do QEMU e handles WinSock nativos. Seu fechamento foi corrigido para `qemu_close`.

A medição revelou também um defeito no helper herdado `qemu_close_socket_osfhandle`: ao restaurar flags, ele usava as
flags antigas como máscara e deixava `HANDLE_FLAG_PROTECT_FROM_CLOSE` ligado. O handle continuava válido com flags 3 após
o fechamento, com três handles retidos por par TCP. `stage_aio.py` agora aplica a correção localizada em `oslib-win32.c`,
preservando o aviso permissivo desse fonte e restaurando explicitamente a máscara do bit de proteção. O diagnóstico
anterior está em `engine/benchmarks/results/2026-12-18-aio-sockets-close-mask.json`.
Depois da correção, **100 ciclos de sockets ficaram em 133 handles em todas as amostras**, incluindo liberação dos eventos próprios.
Não se trata de prova de ausência de vazamentos em todos os recursos do Core/QEMU.

O caminho comum de `aio_poll` agora usa buffers locais até 16 handlers, eliminando duas alocações por chamada; a capacidade
maior continua usando buffers dinâmicos e foi exercitada pelos 64 sockets. Sete rodadas intercaladas por executável,
cada uma com sete medições de 100.000 polls após aquecimento, deram medianas de **755,26 ns antes e 590,24 ns depois**,
redução de cerca de 21,9% nessa campanha. Dados em `2026-12-18-aio-idle-interleaved.json`. O número mede apenas poll
ocioso do hospedeiro; não demonstra o mesmo ganho em firmware nem atendimento a 3,00× no sistema completo.

Os 27 contratos básicos/GSource, cinco concorrentes, GDB guest e HAL com recarga passaram com o novo binário.
O cabeçalho AIO e a infraestrutura async/BH continuam pendentes, assim como o encerramento completo da instância.

O diferencial passou 56/56 execuções. `verify_aio.py` conferiu ambos os fontes ligados (adaptador e correção de fechamento),
o objeto exercitado pelas suítes AIO, as cem amostras de handles e os dados brutos das rodadas intercaladas.
Evidência em `engine/integration/qemu-static/results/2026-12-18-aio-sockets.json`. Nenhum binário foi promovido.

### Cabeçalho e contexto AIO próprios — 18/12/2026

`include/block/aio.h` agora é próprio, GPL-3.0-or-later, para o perfil Windows validado. Expõe os contratos necessários
de callbacks, BHs, timers e corrotinas, com um `AioContext` reorganizado; conserva `GSource` no início para a alocação GLib,
mas não conserva o ABI privado anterior. Os campos de backends POSIX não utilizados não integram essa estrutura.
Outras plataformas são recusadas explicitamente pelo cabeçalho, até haver implementação/validação correspondente.
Isso não altera o ABI entre Core e DLL, que não expõe essa estrutura.

A compilação recompôs 318 alvos e ligou o cabeçalho próprio em **295 objetos da DLL**. O inventário não encontrou
entradas desatualizadas nem depfiles extras ausentes. Os runners passaram a registrar o hash do cabeçalho instalado;
o runner AIO recusa objeto de teste anterior a ele, evitando validar acidentalmente consumidores do layout antigo.
Passaram 27 contratos básicos/GSource, cinco concorrentes, seis do pool, sockets com 100 ciclos e handles estáveis em 133,
GDB guest, HAL com recarga e diferencial UART 56/56. A falha histórica de timer da referência continua registrada.
Evidência cruzada por `verify_aio.py --header` em `engine/integration/qemu-static/results/2026-12-18-aio-header.json`.

`util/async.c` tem aviso permissivo e permanece como implementação de BHs/corrotinas do hospedeiro. Sua permanência
não equivale ao problema de licença do cabeçalho original substituído. A fila virtual própria do MCU e o teardown
completo continuam pendentes, assim como memória física antiga, sockets auxiliares e demais dependências incompatíveis.
Nenhum binário foi promovido; não há aceite de distribuição da DLL completa nem de outras plataformas.

### Barramento físico próprio compartilhado — 18/12/2026

Com memória e armazenamento próprios ativos, DBGMCU agora é anexado ao mesmo `LqMemory` que contém RAM, flash, ROM e
alias de boot. `lq_register_bank_attach` aceita um barramento existente, valida novamente a imagem binária e prepara o
armazenamento dos registradores antes de instalar o dispositivo. O modo que usa apenas MMIO próprio continua criando
um barramento independente. O barramento externo precisa permanecer vivo até a destruição do banco.

`lq_memory_unmap_device` remove o dispositivo exato e seus vínculos de registradores; confere todo o intervalo antes de
alterar qualquer byte e preserva os vizinhos. A destruição de um banco anexado o desmapeia antes de liberar seu estado.
Isso evita deixar ponteiros para registradores liberados no barramento retido. Bancos que possuem seu próprio barramento
continuam destruindo-o integralmente. Testes cobrem remoção entre páginas, identidade do dispositivo, falha sem remoção
parcial, nova instalação, preservação de vizinhos/RAM e independência entre bancos. Os 17 testes do motor passaram.

Nos dois caminhos MMIO, seis recargas passaram 91 verificações cada, incluindo a confirmação do barramento compartilhado.
O modo de MMIO próprio com armazenamento legado passou 37 verificações em seis recargas. GDB guest e HAL sob relógio
racional passaram. O TCG ainda traduz RAM por RAMBlocks/infraestrutura antiga, e o banco próprio integrado ainda é apenas
DBGMCU. A unificação não representa migração dos demais IPs nem retirada de `system/memory.c`/cabeçalhos antigos.

O diferencial passou 56/56 execuções. Inventário sem entradas desatualizadas ou depfiles extras ausentes, com a única
origem não resolvida ainda sendo `version.rc_version.o`. `verify_mmio.py --descriptor --storage --shared-bus` cruzou
fontes, Core/DLL/firmware e ambas as campanhas. Evidência em
`engine/integration/qemu-static/results/2026-12-18-shared-bus.json`. Nenhum binário foi promovido.

### Consulta física sem efeitos colaterais — 18/12/2026

`lq_memory_translate` acrescenta ao barramento próprio a consulta necessária para um adaptador de CPU: devolve ponteiro
direto quando o intervalo é memória comum permitida e `NULL` para MMIO/bit-band, ou uma falha de argumento, mapeamento,
permissão ou alinhamento. A consulta não chama dispositivos, não lê/limpa registradores e não altera o estado do barramento.
Um ponteiro direto só permanece válido enquanto seu mapeamento existir; os checks de MPU/privilégio continuam sendo da CPU.

Testes cobrem RAM cruzando páginas, ROM com leitura/execução e escrita negada, MMIO sem callbacks, registrador read-clear
inalterado, intervalo que mistura registrador e callback, bit-band sem ponteiro direto e limites do espaço de endereços.
Os 17 testes do motor passaram; o teste de memória ampliado passou em MSVC Release e GCC C11 com `-Wall -Wextra -Werror`.
Essa nova consulta ainda não é chamada pela DLL/TCG e não foi usada para declarar retirada da tradução antiga ou aceite de MPU.
É a próxima fronteira a integrar ao caminho lento da TLB; os resultados de firmware anteriores continuam referentes à DLL anterior.

### Consulta própria no preenchimento da TLB — 18/12/2026

Integração posterior: `LASECSIMUL_LQEMU_TLB=owned`, junto de armazenamento próprio, consulta o `LqMemory` ao preencher
a TLB para regiões com backing direto. O endereço físico é resolvido pelo barramento do descritor e o ponteiro retornado
passa a fornecer o addend da entrada. A ponte exige concordância com o backing apresentado aos RAMBlocks e aborta diante
de divergência; regiões não pertencentes ao armazenamento próprio seguem o caminho anterior. Permanece desligada por padrão.

Isso **não é uma TLB nova nem remoção da tradução física antiga**. A busca da seção QEMU ainda fornece metadados para
dirty tracking/invalidação de código, política de stores em ROM, watchpoints e identificação dos dispositivos. MPU/privilégio
continuam sob o modelo ARM. Nesta ponte a consulta própria exige leitura da página; não aplica uma política NX nova de
descritor nem muda permissões de execução do núcleo. Os RAMBlocks e buffers seguem retidos até seu teardown completo.

Seis recargas em cada caminho MMIO passaram 97 verificações, incluindo a seleção da consulta própria. O firmware dedicado
registrou 18 fills por instância com flash e SRAM identificadas pelos índices da imagem do descritor. A variante desativada
passou 91 verificações. Autoteste completo STM32, HAL com relógio racional e regressões de GDB guest passaram, incluindo
MPU, flash somente leitura e acessos reais a SRAM/CCM. O teste C11 de memória passou também em GCC com warnings como erros.
Os 17 testes do motor passaram. Relatórios em `engine/benchmarks/results/2026-12-18-owned-tlb*.json`.

O diferencial passou 56/56 execuções. `verify_mmio.py --descriptor --storage --shared-bus --owned-tlb` cruzou hashes,
imagem compilada, inventário e fills de flash/SRAM nas duas campanhas. Evidência em
`engine/integration/qemu-static/results/2026-12-18-owned-tlb.json`. Nenhum binário foi promovido.

### Bit-band de SRAM pelo barramento próprio — 18/12/2026

`LASECSIMUL_LQEMU_BITBAND=owned`, com armazenamento próprio, direciona acessos alinhados de palavra da janela SRAM
`0x22000000` ao `LqMemory`, sem read/modify/write pelo mapa físico antigo. A janela continua cobrindo o primeiro MiB
de SRAM arquitetural, mas somente os endereços de backing realmente mapeados são acessíveis. O motor C11 foi corrigido
para usar **apenas o bit 0** do valor escrito: 2 limpa e 3 seta o bit selecionado. Testes unitários cobrem esses valores.
Bit-band de periféricos e acessos menores que palavra continuam no caminho anterior; não foram migrados implicitamente.

A escrita própria conserva a invalidação de código e dirty tracking do TCG por seus metadados de RAMBlock. O dirty bit
de código não é marcado como resolvido enquanto outras traduções da página ainda podem existir. Isso é necessário para
que uma escrita normal posterior também invalide código. A integração mantém essa dependência de QEMU explicitamente;
não há retirada completa da tradução física ou política nova de MPU/privilégio.

O firmware dedicado testa os 32 bits, valores não canônicos, preservação dos vizinhos e código automodificável: uma função
em RAM é alterada por bit-band; outra, na mesma página, é alterada por store normal. Ambas retornam o resultado novo.
Seis recargas em cada caminho MMIO passaram 109 verificações, com 32 leituras e 35 escritas bit-band próprias por instância.
A referência preservada e o modo desativado passaram o mesmo resultado de firmware em seis recargas, pelo caminho antigo.
GDB guest confirmou words, leitura pelo depurador e store de byte no fallback. Autoteste STM32, HAL sob relógio racional
e os 17 testes do motor passaram. Registros em `engine/benchmarks/results/2026-12-18-owned-bitband*.json`.
O experimento fica desligado por padrão e não demonstra equivalência de todos os acessos bit-band de periféricos.

O diferencial UART passou 56/56 execuções. Inventário sem entradas desatualizadas ou depfiles extras ausentes.
`verify_mmio.py --descriptor --storage --shared-bus --owned-tlb --bitband --bitband-reference ...` cruzou os fontes,
imagem, Core/DLL/firmware e os resultados de referência/candidata. Evidência em
`engine/integration/qemu-static/results/2026-12-18-owned-bitband.json`. Nenhum binário foi promovido.

### Semântica de registradores no descritor binário v2 — 18/12/2026

O XML de registradores aceita agora `w1c`, `w1s` e `read-clear`, opcionais e zerados por padrão. A imagem binária padrão
passou a `LQCHIP2`, versão 2, com três palavras adicionais por registrador. O leitor aceita também imagens v1 e o compilador
oferece `--format 1` para descritores sem esses efeitos; recusa exportação v1 se ela perder semântica. A versão do esquema
XML continua 1. O formato e as regras estão em `engine/chips/FORMAT.md`; o XSD inclui os novos atributos.

Compilador e leitor binário verificam independentemente largura, conflitos W1C/W1S, inclusão na máscara gravável e
compatibilidade com o acesso de leitura/escrita. `register_bank.c` carrega as máscaras no motor existente. Os testes
exercitam read-clear em bytes selecionados, W1C/W1S misturados com bits comuns, preservação de outras posições e reset
sem aplicar semântica de escrita. Também rejeitam máscaras inválidas e continuam lendo/carregando imagens v1.
Os 19 testes do motor passaram em MSVC; o carregador passou com imagens v1/v2 em GCC C11 com warnings como erros.

A DLL experimental já embute e abre a imagem v2, registrando `descriptor_format=2`. Seis recargas em cada caminho MMIO
passaram 109 verificações; GDB guest e HAL com recarga passaram. O DBGMCU real não ganhou efeitos fictícios: suas novas
máscaras permanecem zeradas. A validação W1C/W1S/read-clear é do banco genérico, não aceite de IRQ/DMA de um novo periférico.
Importação completa de registradores, modelos dos outros IPs e remoção da infraestrutura de memória antiga continuam pendentes.

O diferencial entre DLLs com imagem v1/v2 passou 56/56 execuções. `verify_mmio.py` recompilou o XML, conferiu a imagem v2
embutida e sua seleção em runtime, além de fontes, inventário, hashes e campanhas de referência/candidata. Evidência em
`engine/integration/qemu-static/results/2026-12-18-format2.json`. Nenhum binário foi promovido.

### Recursos TCG por CPU — experimento de 17/12/2026

`stage_cpu_tcg_exit.py` compõe os encerramentos anteriores e retira as tabelas TLB e o cache de saltos de cada CPU parada,
antes da drenagem final RCU. A chamada repetida do destrutor é inofensiva; um autoteste exerce essa repetição. A ativação exige
`LASECSIMUL_LQEMU_CPU_TCG_RELEASE=1`, `LASECSIMUL_LQEMU_RCU_STOP=1` e `LASECSIMUL_LQEMU_TCG_RELEASE=1`.
Permanece desligada por padrão. A CPU e os contextos do tradutor continuam alocados; o módulo continua carregado.

O lifecycle passou 55 verificações com seis recargas, partida nunca executada e encerramento pausado. A matriz passou também
nos modos padrão (17), apenas cache/RCU (39), CPU sem cache (39) e CPU sem RCU (31), confirmando as dependências de ativação.
Os relatórios estão em `engine/benchmarks/results/2026-12-17-cpu-tcg-*.json`.

Na campanha de cinco partidas/paradas, ambas as versões já liberam os 128 MiB de código executável. A candidata retirou
mais 7.864.384 bytes de tabelas por instância. A memória privada após a quinta parada ficou em 55.947.264 bytes (53,4 MiB),
contra 97.079.296 bytes (92,6 MiB) na referência. O número de threads após cada parada permaneceu em seis.
Ainda há crescimento residual: esses resultados não demonstram liberação completa nem autorizam descarregar a DLL.

Foi corrigida também a montagem dos logs no Core: a mensagem de término do hospedeiro agora fica separada dos fragmentos
recebidos pelo pipe, impedindo sua inserção no meio de uma linha da DLL. A falha diagnóstica anterior foi preservada em
`2026-12-17-cpu-tcg-exit-log-interleave.json`; os testes passaram com o Core corrigido e marcadores completos.
HAL sob relógio racional, recarga, regressões do GDB guest e os 14 testes do motor passaram. Isso não valida depurador nativo.

O diferencial passou 56/56 execuções nos quatro casos e sete rodadas por binário. `verify_cpu_tcg_exit.py` validou o
inventário compilado, a composição dos fontes, hashes de Core/DLL, lifecycle, matriz e ambas as campanhas de memória.
Resultado em `engine/integration/qemu-static/results/2026-12-17-cpu-tcg-exit.json`. Nenhum binário foi promovido.

### Memória/MMIO própria no TCG — 18/12/2026

`stage_mmio.py` conecta o motor C11 `memory.c` ao DBGMCU do STM32F405. O bloco próprio
`engine/ip/src/dbgmcu.c` usa registradores genéricos, identidade somente leitura e máscaras de escrita.
Ativação experimental: `LASECSIMUL_LQEMU_MEMORY=owned`; permanece desligada por padrão.
O TCG acessa esse banco diretamente nos caminhos otimizado e genérico. A ponte ainda usa a TLB e o mapa físico antigos:
**não remove `system/memory.c`, `exec/memory.h` nem `exec/address-spaces.h` da DLL**.

O firmware `mmio-dbgmcu.elf` exerce palavras, bytes e meias palavras. Em seis recargas de cada caminho, foram confirmadas
903 leituras e 137 escritas reais por CPU, com zero erros. A partida nunca executada também libera o mapa próprio.
`LASECSIMUL_LQEMU_MMIO_GENERIC=1` força o caminho genérico nessa região, incluindo a resolução do intermediário de subpágina.
Resultados em `engine/benchmarks/results/2026-12-18-owned-mmio{,-generic}.json`.

Na referência preservada, o mesmo firmware encontrou 498 erros de leitura parcial e cinco de escrita parcial, sem erros
de palavra/identidade. O comportamento próprio preserva os outros bytes graváveis em escritas parciais. Essa diferença
é intencional e fica registrada separadamente da comparação UART. A regressão direta de GDB confirma identidade somente
leitura e o mesmo banco para uma escrita executada pela CPU e escritas de byte/meia palavra pelo depurador.
HAL sob relógio racional e os 15 testes do motor passaram. Freeze de periféricos pelos bits DBGMCU ainda não é modelado,
como na referência; descritores, IRQ/DMA, RAM e demais regiões ainda precisam ser integrados.

A comparação UART passou 56/56 execuções (quatro casos, sete rodadas por binário, partida zero e fibra confirmadas).
`verify_mmio.py` cruzou os hashes de Core, DLL e firmware, os fontes de staging, o inventário compilado e as campanhas
otimizada/genérica. Evidência em `engine/integration/qemu-static/results/2026-12-18-owned-mmio.json`.
O modo desativado passou seis recargas e 24 verificações, preservando o comportamento anterior. Nenhum binário foi promovido.

### Banco de registradores por descritor — 18/12/2026

O XML F405 e seu gerador reproduzível agora incluem IDCODE, CR, APB1_FZ e APB2_FZ do DBGMCU.
`register_bank.c` cria um barramento e armazenamento próprios a partir da imagem binária, com base, largura, permissões,
reset e máscara lidos dos registros. O armazenamento sobrevive à liberação da imagem. O leitor binário também rejeita
sobreposição de registradores, independentemente da validação XML. Testes cobrem escrita parcial, reset, identidade,
nome ausente e periférico sem registros. Os 16 testes do motor passaram.
Essa nova criação por descritor ainda não está ligada à ponte do TCG; o teste real anterior usa a inicialização fixa.
Não representa importação SVD completa, remoção de infraestrutura GPL nem conclusão das etapas 5/8.

**Integração posterior no mesmo dia:** `stage_mmio.py` agora compila e embute a imagem F405, liga o leitor binário e
`register_bank.c` na DLL e cria DBGMCU por esse banco. Base, identidade, permissões e máscaras vêm da imagem; a ponte
não usa mais `lq_dbgmcu_map`. Os caminhos otimizado e genérico passaram 37 verificações cada em seis recargas,
confirmando a seleção `descriptor=stm32f405rg`, 903 leituras e 137 escritas reais por instância. CPU/GDB compartilham
o banco, HAL com relógio racional e os 16 testes passaram. A configuração dos outros periféricos e o mapa físico antigo
permanecem. Nenhum binário foi promovido.

O diferencial entre a DLL de banco fixo e a de descritor passou 56/56 execuções. `verify_mmio.py --descriptor`
recompilou o XML para conferir os bytes embutidos e cruzou inventário, hashes de Core/DLL/firmware e ambas as campanhas.
Resultado em `engine/integration/qemu-static/results/2026-12-18-descriptor-mmio.json`.

### Armazenamento físico por descritor — 18/12/2026

`chip_memory.c` monta as seis regiões F405 e possui RAM/ROM/flash, sem fontes ou cabeçalhos QEMU. O alias de boot
compartilha o armazenamento da flash; RAM começa zerada e ROM/flash em `0xff`. Provisionamento de firmware permite
preencher regiões somente leitura sem mudar permissões do guest. A imagem binária não precisa permanecer viva.
Testes verificam alias, limite de região, ausência de escrita parcial em erro, alinhamento, permissões, memória cruzando
páginas e isolamento de instâncias. O montador ainda não fornece o backing usado pelo TCG; não remove a memória antiga.

**Integração posterior no mesmo dia:** a opção experimental `LASECSIMUL_LQEMU_STORAGE=owned` faz o STM32 usar os buffers
próprios para flash, SRAM, CCM, system ROM e option bytes. O backing é alinhado a 4 KiB e apresentado ao TCG por
`memory_region_init_ram_ptr`; a ponte recusa divergências entre base/tamanho do descritor e o mapa atual da placa.
O alias de boot ainda é instalado pela infraestrutura QEMU, compartilhando a mesma flash. Portanto isso muda a propriedade
do armazenamento, **não substitui a TLB, os RAMBlocks ou o mapa físico** nem remove os arquivos incompatíveis da DLL.

Seis recargas em cada caminho MMIO passaram 73 verificações, incluindo as cinco regiões próprias. Firmware de autoteste
da placa, HAL com relógio racional, GDB guest e os 17 testes do motor passaram. O GDB confirma alias de boot, stores reais
em SRAM/CCM, flash somente leitura para CPU e identidade na ROM. Relatórios em
`engine/benchmarks/results/2026-12-18-owned-storage{,-generic}.json`.
Os buffers permanecem alocados após parar a vCPU porque dispositivos e RAMBlocks ainda os referenciam; o log registra
`owned storage retained: RAMBlock/device teardown pending`. Não há alegação de liberação de RAM nem de unload seguro.

O diferencial com a DLL anterior passou 56/56 execuções. `verify_mmio.py --descriptor --storage` cruzou imagens, hashes,
fontes compilados e as duas campanhas de recarga. Resultado em
`engine/integration/qemu-static/results/2026-12-18-owned-storage.json`. Nenhum binário foi promovido.

### Mapa físico instalado pelo descritor — 18/12/2026

No modo `LASECSIMUL_LQEMU_STORAGE=owned`, o adaptador agora resolve os seis vínculos semânticos da placa e instala as
regiões usando base e tamanho da imagem compilada. O destino e tamanho do alias de boot também vêm do descritor.
A resolução de todos os vínculos é conferida antes da instalação; nomes ausentes, duplicados e buffers de ROM pequenos
demais para os campos da identidade são recusados. O preenchimento da ROM usa o tamanho real das regiões, inclusive
para o campo de capacidade de flash. O caminho desativado mantém a construção anterior da placa.

As seis recargas passaram 85 verificações por caminho MMIO, incluindo a região boot e seu destino flash. GDB guest,
autoteste da placa e HAL com relógio racional passaram. Os vínculos de objetos de dispositivos ainda são específicos
do F405. A ponte continua usando QEMU para RAMBlocks, tradução física e TLB; permissões de execução continuam sob o
modelo ARM/MPU existente, sem um novo mecanismo NX derivado do descritor. O armazenamento continua retido ao parar.
Isso não equivale à remoção das dependências GPL nem ao suporte de um segundo chip somente por XML.

O diferencial passou 56/56 execuções. O modo desativado passou HAL com recarga. Inventário sem objetos desatualizados
ou depfiles extras ausentes; `version.rc_version.o` continua a única origem não resolvida. Evidência cruzada por
`verify_mmio.py --descriptor --storage` em `engine/integration/qemu-static/results/2026-12-18-descriptor-map.json`.
Nenhum binário foi promovido.

### Etapa 4: exclusão do controle externo QOM [C, M]

`qom/qom-qmp-cmds.c`, com a cláusula histórica catalogada na auditoria,
foi retirado da DLL. `no-qom-control.c`, independente GPL-3.0-or-later,
recusa os oito comandos externos: qom-list/get/set/list-types/list-properties,
device-list-properties e object-add/del. Não consulta propriedades, não cria
objetos e não altera o modelo. O QOM interno, necessário aos dispositivos
existentes, permanece. Não foram encontrados consumidores desses comandos
no Core, extensão ou adaptadores; a descoberta de propriedades pela opção
CLI de ajuda de dispositivo também passa a receber indisponibilidade.

O teste real QMP passou nas oito recusas, incluindo object-add com parâmetros
válidos no schema, e em status/reset/quit posteriores (35 respostas no total).
O compositor preserva a exclusão anterior de HMP no arquivo Meson compartilhado.
O inventário confirmou uma troca de fonte, sem alteração dos demais fontes:
**720 objetos, 719 fontes e 725 inclusões**, sem inputs mais novos ou depfiles
extras ausentes. A composição passou a **64 outputs e 34 entradas de exclusão**.

Passaram **56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas e **21 testes** do motor. As recusas
de migração, snapshots, dirty bitmap e multifd foram repetidas na nova DLL.
Evidências em `engine/integration/qemu-static/results/2026-12-18-no-qom{,-runtime}.json`
e dados brutos `engine/benchmarks/results/2026-12-18-no-qom-*.json`.

Permanecem dependências auditadas em memória, monitor/QMP, migração e cabeçalhos,
além da integração completa do motor. Este passo não conclui a etapa 4 nem
mede desempenho de 3,00×; os fatores solicitados continuam externos ao tempo
virtual dos dispositivos. Nenhum binário foi promovido.

### Substituição do pool de trabalho do hospedeiro — 18/12/2026

`stage_thread_pool.py` instala `thread-pool.c` e `block/thread-pool.h` próprios, GPL-3.0-or-later, na DLL de desenvolvimento.
O componente usa filas FIFO protegidas por mutex para trabalhos e conclusões, workers joinable e conclusão no AioContext.
Cancelamento de trabalho ainda na fila entrega `-ECANCELED`; trabalho já executando termina normalmente.
O caminho de corrotina suspende o chamador até a conclusão. Workers aposentados são recolhidos antes de novo crescimento;
o destrutor exige ausência de trabalhos pendentes e junta os workers. Isso não é o encerramento completo de uma instância QEMU.

Os seis testes originais de contrato passaram tanto na referência quanto no substituto: submit, submit-aio, submit-co,
submit-many (100 trabalhos), cancel e cancel-async. O runner `test_thread_pool.py` liga os objetos reais de teste/AIO/corrotinas;
o perfil de biblioteca exige apenas um provedor de stderr e ligação explícita de libiconv para o executável de testes.
Resultados em `engine/benchmarks/results/2026-12-18-thread-pool-{reference,candidate}.json`.
Esses seis casos não demonstram toda a cobertura de reconfiguração de limites, expiração de workers e teardown sob stress.

O inventário confirmou fonte próprio e cabeçalho próprio em seis objetos, sem entradas mais recentes que os objetos nem
depfiles extras ausentes. HAL com recarga e GDB guest passaram. A implementação ainda inclui a API antiga `block/aio.h`
e usa BHs/corrotinas QEMU; trocar este par de arquivos não elimina AIO nem torna a DLL distribuível.

O diferencial passou 56/56 execuções, quatro casos e sete rodadas por binário, com início zero e fibra confirmados.
`verify_thread_pool.py` cruzou inventário, fontes de staging, hash da DLL, objeto do pool testado e os relatórios dos seis
contratos. Evidência em `engine/integration/qemu-static/results/2026-12-18-thread-pool.json`. Nenhum binário foi promovido.

Campanha complementar de ciclo de vida: `test_thread_pool_lifecycle.py` compila a mesma implementação própria com os
objetos reais de AIO e observa os contadores internos sob mutex, sem hooks nem timeout reduzido na produção.
Passaram limites mínimo/máximo, redução de dois para um worker com 24 trabalhos, aposentadoria pelo timeout real de
dez segundos, crescimento para três workers e recolhimento dos handles aposentados. Quarenta callbacks passaram por
`aio_poll` reentrante, preservando resultado negativo e entrega na thread dona do contexto. Vinte e um ciclos completos
de criação/encerramento passaram; nos vinte ciclos após aquecimento, handles do processo ficaram em 126 em cada amostra.
O valor inicial anterior ao aquecimento era 128. A primeira comparação por igualdade absoluta falhou porque o total
diminuiu; esse diagnóstico foi preservado em `2026-12-18-thread-pool-lifecycle-initial-baseline.json`.

O verificador recompôs as amostras e cruzou os hashes dos fontes com o staging e o inventário anteriores. Evidência
complementar em `engine/integration/qemu-static/results/2026-12-18-thread-pool-lifecycle.json`. O fonte da DLL não mudou
nesta campanha, portanto o diferencial anterior continua cobrindo o mesmo binário. Isso valida o pool isolado, não a
retirada dos produtores AIO, RAMBlocks, dispositivos e demais recursos na recarga completa do QEMU.

### Resolução SPI e ligação SSI próprias [C, M]

`engine/signal/{include/lqemu/spi.h,src/spi.c}` implementa resolução síncrona de quadros de 32 bits, seleção por polaridade,
callback raw e mudanças de CS. O chamador fornece a ordem dos alvos; o despacho não aloca nem altera o tempo. A combinação OR
preserva o contrato do SSI anterior, não modela eletricamente a contenção. `engine/integration/qemu-static/ssi.c` liga essas
regras a dispositivos/propriedades QOM e substitui o fonte GPL-2.0-only `hw/ssi/ssi.c`. O cabeçalho SSI existente permanece.
Metadados compatíveis de migração de CS permanecem até a exclusão desse subsistema do perfil; não foram aprovados como migração.

O teste independente cobre todas as polaridades, níveis e raw, 256 combinações de seleção de oito alvos, resposta combinada,
callback de CS somente na mudança e estado anterior visível durante o callback. Passou no MSVC e GCC C11 com
`-Wall -Wextra -Werror`. Quatorze testes do motor passaram no MSVC.

O fixture opt-in `LASECSIMUL_SSI_SELFTEST=1` executou **21 verificações com dispositivos QOM reais**, tanto no SSI antigo quanto
no próprio: barramento vazio, criação/realização, lookup por CS, polaridades, raw, callbacks, resposta combinada, duplicação de
índice rejeitada e remoção de dispositivos. Sem a variável, os tipos/dispositivos de teste não são registrados/criados.
O binário antigo instrumentado ficou separado, somente para contratos. O modo `--reference-contract-only` do staging fica
marcado no manifesto e é recusado pelo verificador de aceite; a candidata final foi recompilada com o fonte próprio.
Evidência de contratos: `engine/integration/qemu-static/results/2026-12-17-ssi-contracts.json`.

O inventário final confirmou o fonte próprio ligado na DLL; comparado ao passo anterior, só mudou `hw/ssi/ssi.c` e entraram
`include/lqemu/spi.h` e o fixture `.inc`. Não havia entradas mais recentes que os objetos nem depfiles extras ausentes;
`version.rc_version.o` continua sem origem no banco. A referência preservada tem o mesmo hash da DLL aprovada no passo anterior.

**56/56 execuções diferenciais passaram**, sete rodadas por versão nos quatro casos UART, relógio antigo, início zero e fibra
confirmados. A comparação complementar executou os firmwares existentes `spi-m3-b3-t1.elf`, `spi-m4-b3-t1.elf` e `hal-spi-b3.elf`
nos dois binários, três linhas completas por execução, e todas coincidiram. Essa campanha de seis execuções cobre SPI byte a
byte, DMA-WFI e HAL sem display; não representa medição de desempenho nem uma campanha de observadores elétricos.
Evidências em `engine/benchmarks/results/2026-12-17-ssi-{differential,spi-firmware}.json`.

`verify_ssi.py` cruzou contratos, fontes, inventário e hashes dos binários/firmwares testados. Resultado em
`engine/integration/qemu-static/results/2026-12-17-ssi.json`. Duas placas com recarga, HAL sob relógio racional e regressões diretas
de GDB também passaram; os logs confirmam criação da fibra e retorno de `lqemu_main`, com hashes/contagens registrados.
Esse aceite remove o fonte SSI incompatível do perfil medido. **Não encerra a etapa 7**: faltam o motor completo de sinais,
temporização e observadores, demais protocolos e contenção elétrica; também continuam pendentes os outros grupos da etapa 4.

### Buffers fragmentados próprios ligados na DLL [C, M]

`engine/integration/qemu-static/{iov.c,include/qemu/iov.h}` substituem o fonte e o cabeçalho de IOV da auditoria. Implementação
nova GPL-3.0-or-later: cópia/preenchimento sem alocação, vistas, descarte reversível, vetores externos/embutidos/dinâmicos,
fatias e clonagem de descritores, preservando as relações entre buffers sobrepostos. O gerenciamento de vetores dinâmicos e a
clonagem alocam descritores; o caminho Windows de transferência de payload não aloca nem reúne os dados em um buffer auxiliar.
Ele usa os wrappers de sockets existentes, ainda pendentes na auditoria, e preserva transferências curtas, EINTR, bloqueio e
erros fatais. O backend de hexdump continua sendo o helper compatível existente.

O modelo de buffer contínuo cobre 1.000 configurações de fragmentos, incluindo descritores vazios, bordas, cópia, preenchimento,
descarte/undo, fatias e seus metadados. Mais 200 configurações com sobreposição conferem a clonagem e o primeiro byte divergente.
A comparação usa o objeto antigo preservado, com símbolos renomeados, fora da DLL. O fixture de streams confere transferências
parciais, EINTR, EAGAIN, erro fatal e EOF. Registra uma diferença deliberada: envio retornando zero sem progresso encerra na
versão nova; o antigo repetia a chamada. O fixture interrompe essa repetição depois de duas observações, sem travar o teste.

Os testes passaram no GCC C11 com `-Wall -Wextra -Werror`. Um teste WinSock real verificou 8 KiB fragmentados, envio/recepção,
socket não bloqueante, recepção parcial e EOF. Os seis testes originais de IOV do QEMU passaram em harness isolado com o motor
novo; o caso original de sockets é vazio no Windows, portanto a cobertura de sockets vem do teste próprio. Doze testes do motor
passaram no MSVC. Evidência de contratos: `engine/integration/qemu-static/results/2026-12-17-iov-reference.json`.

`stage_iov.py` instala os dois componentes na worktree de desenvolvimento, registra hashes e recusa alterações desconhecidas.
Após recompilar e ligar a DLL, o inventário confirmou o fonte próprio e o cabeçalho próprio em **200 objetos**. Não havia entradas
mais novas que os objetos nem depfiles extras ausentes. Comparado ao inventário anterior, só mudaram `util/iov.c` e
`include/qemu/iov.h`. `version.rc_version.o` continua explicitamente sem origem no banco de compilação.

**56/56 execuções diferenciais passaram**, sete rodadas de cada versão nos casos 1, 2, 3 e duas placas, relógio antigo nos dois
lados, início zero e fibra confirmados. A referência preservada tem o mesmo hash da DLL aprovada no passo anterior de bitmap.
`verify_iov.py` cruzou contratos, inventário e binário testado. Evidência: `engine/integration/qemu-static/results/2026-12-17-iov.json`.
O aceite cobre esse componente no perfil Windows de desenvolvimento; não aprova POSIX, datagramas ou distribuição da biblioteca,
não resolve o clock racional e não encerra a etapa 4.

Com a DLL de IOV própria passaram duas placas com recarga, firmware HAL sob relógio racional e as regressões diretas de GDB.
Os logs confirmam criação da fibra e retorno de `lqemu_main` nas recargas; seus hashes e contagens foram anexados ao resultado.

### Campos de registradores próprios ligados na DLL [C, M]

`engine/core/include/lqemu/field.h` implementa máscaras, extração com/sem sinal e escrita de campos de até 64 bits. A extração
com sinal não desloca inteiros negativos nem converte um unsigned fora da faixa de int64 para signed. O modelo independente,
bit a bit, cobriu as **2.080 combinações** não vazias de posição/comprimento com 32 amostras por combinação, mais campos vazios
e entradas inválidas. Os helpers C11 passaram em MSVC e GCC.

`engine/integration/qemu-static/include/hw/registerfields.h` é uma fachada GNU nova GPL-3.0-or-later para as declarações e macros
existentes. Preserva identificadores, endereços/índices, máscaras, valores com sinal, campos compartilhados e arrays. A escrita
avalia o valor antes do storage, uma vez cada; arrays na fachada nova calculam sua base uma vez. A fachada permanece no perfil
GNU do QEMU e os helpers do motor são C11. O include transitivo de `qemu/bitops.h`, LGPL-2.1-or-later, é mantido na versão instalada.

`test_fields_reference.py` compilou **60 declarações × 256 rodadas** contra os cabeçalhos antigo preservado e próprio. Checksum,
constantes e avaliação de argumentos coincidiram. O teste de compilação com `-Werror=overflow` confere o aviso do valor unsigned
8 em campo de 3 bits e a aceitação dos demais valores selecionados, incluindo as regras de truncamento signed desse compilador.
Não afirma que todo overflow signed produz aviso. O cabeçalho antigo declara `FIELD_SEX8/16` mas depende de helpers ausentes
`sextract8/16`: o teste confirma essa falha antiga de compilação. As macros novas de 8/16 bits com sinal são conferidas por modelo
bit a bit; não foram apresentadas como comparação com um helper antigo funcional.

`stage_fields.py` instala os dois cabeçalhos na worktree isolada e registra hashes. Após recompilar 77 passos e ligar a DLL, o
inventário confirmou os cabeçalhos próprios em **71 objetos**, sem entradas mais novas que os objetos nem depfiles extras ausentes.
Comparado ao inventário anterior, só mudaram `include/hw/registerfields.h` e o cabeçalho novo `include/lqemu/field.h`; não houve
alteração de hash de fontes `.c`. O recurso `version.rc_version.o` continua sem origem no banco de compilação.

**56/56 execuções diferenciais passaram**, sete rodadas por versão nos casos 1, 2, 3 e duas placas, relógio antigo nos dois lados,
início zero e fibra confirmados. A referência preservada é a DLL do passo anterior de IOV. `verify_fields.py` cruzou contratos,
fontes, inventário e identidade da DLL testada. Evidências em `engine/integration/qemu-static/results/2026-12-17-fields-reference.json`
e `2026-12-17-register-fields.json`. Treze testes do motor passaram no MSVC. Esse aceite cobre operações e declarações de campos
no perfil Windows medido; não implementa novos comportamentos de periféricos, não aprova a distribuição da DLL e não encerra as
etapas 4, 8 ou 9.

### Política própria de ações de ciclo de vida [C, M]

`engine/integration/qemu-static/{runstate-action.c,include/sysemu/runstate-action.h}` substituem o fonte e o cabeçalho
GPL-2.0-only da política de ações. Implementação nova GPL-3.0-or-later, mantendo os tipos QAPI e a política padrão
reset/poweroff/shutdown. Somente opções presentes alteram o estado; o watchdog observa reboot/panic atualizados antes de
shutdown e seus efeitos colaterais permanecem. A implementação não depende do parser de opções antigo.

`test_actions_contracts.py` compilou tanto o código antigo, obtido do HEAD em arquivos temporários, quanto o próprio com o
mesmo fixture: **1.792 combinações passaram em cada versão**. O teste cobre todas as combinações de flags e enums do perfil,
ponteiro `Error **` nulo/não nulo, ordem de atualização observável pelo watchdog e preservação dos efeitos do callback.
`test_actions_qmp.py` enviou **117 comandos reais por executável** por TCP local, incluindo `set-action`, reset, consulta de
estado e quit; todos retornaram sucesso e os estados finais coincidiram. Não foi usado stdio para esse teste no Windows.

`stage_actions.py` instala os dois arquivos na worktree isolada e registra os hashes. Após recompilar sete passos e ligar a
DLL, o inventário confirmou o fonte próprio e o cabeçalho próprio em **cinco objetos**, sem entradas mais novas que os objetos
nem depfiles extras ausentes. Comparado ao inventário anterior, só mudaram `system/runstate-action.c` e
`include/sysemu/runstate-action.h`. O recurso `version.rc_version.o` continua sem origem no banco de compilação.

**56/56 execuções diferenciais passaram**, sete rodadas por versão nos casos 1, 2, 3 e duas placas, relógio antigo nos dois lados,
início zero e fibra confirmados. A referência preservada é a DLL do passo anterior de SSI. `verify_actions.py` cruzou contratos,
QMP real, fontes, inventário e identidade dos binários. Evidências em `engine/integration/qemu-static/results/2026-12-17-actions*.json`
e `engine/benchmarks/results/2026-12-17-actions-differential.json`.

Esse aceite cobre a seleção de ações no perfil de desenvolvimento. **Não resolve a recarga sem vazamento:** o laço de callbacks
RCU permanece permanente e o Core mantém o módulo carregado; a liberação da memória/TCG e o encerramento integral continuam
pendentes. O teste de quit/reset não demonstra que `FreeLibrary` seria seguro. Monitor/QMP ainda são compatibilidade durante
o desenvolvimento e permanecem no grupo a excluir da compilação MCU final. As etapas 4 e seguintes continuam abertas.

Com essa DLL passaram também duas placas com recarga, HAL sob relógio racional e as regressões diretas de GDB. Os logs
confirmam criação da fibra e retorno de `lqemu_main` nas recargas; hashes e contagens foram anexados ao resultado. Os 14 testes
do motor continuam passando. Esses testes funcionais não medem liberação dos recursos retidos pela biblioteca.

### Saída cooperativa da vCPU em fibra [C, M]

A vCPU P5 permanecia suspensa num laço sem saída, e `DeleteFiber` descartava sua pilha com notifier/registro RCU ainda ativos.
`engine/integration/qemu-static/stage_fiber_exit.py` acrescenta pontos de saída ao laço e às esperas, mais a exportação opcional
`lqemu_vcpu_prepare_stop`. A saída remove o notifier de força RCU e o registro de leitor da vCPU, limpa `current_cpu`, solta a BQL
e retorna ao host. O trampoline do Core cede à fibra host após o retorno; não retorna diretamente da entrada Windows, pois isso
encerraria a thread worker. A marcação de saída é conferida antes do pedido de shutdown do laço de E/S.

O primeiro teste mostrou que a parada vinha da thread de IPC, diferente da dona da fibra. `SimulationSession` agora encaminha a
parada anterior à carga e `stopMcuFirmware` pela fila de comandos da worker. No encerramento da sessão, as MCUs são paradas pela
fila enquanto a worker ainda existe; o restante do teardown continua após `Scheduler::stop()`. A carga conserva o mecanismo de
chamadas de Scheduler diferidas fora dos mutexes de lifetime. A exportação é opcional: o Core novo também foi testado com a DLL
anterior, que conserva o comportamento P5 de compatibilidade.

`engine/benchmarks/lib/stm32-fiber-exit.mjs` passou em **17 verificações**: carga pausada em zero sem criar fibra, parada antes da
primeira instrução, seis recargas alternando parada pausada/em execução e encerramento final da sessão pausada. As sete fibras
criadas no teste finalizaram na mesma thread dona. Cada parada explícita conferiu o log real
`vcpu fiber exited; RCU reader detached`; a worker permaneceu viva e executou a carga seguinte. A campanha geral de
`2026-12-17-fiber-exit-differential.json` passou em **56/56 execuções**, sete rodadas por binário nos quatro casos, início zero,
fibra confirmada e linhas inteiras idênticas. A referência preservada tem o hash da DLL do passo anterior de políticas de ações.

Core e DLL foram recompilados. O inventário final confirmou somente as mudanças esperadas em `tcg-accel-ops-rr.c`, `lqemu-dll.c`
e `lqemu_inproc.h`, sem entradas mais novas que os objetos nem depfiles extras ausentes. `verify_fiber_exit.py` cruzou hashes do
Core/DLL, fonte instalado, inventário e ambas as campanhas. Evidência em
`engine/integration/qemu-static/results/2026-12-17-fiber-exit.json`. Passaram também duas placas com recarga, HAL sob relógio
racional, regressões diretas de GDB e os 14 testes do motor.

**Limite:** esse passo não encerra a thread RCU de callbacks, não libera toda a memória/TCG e não descarrega a DLL. Não houve
aceite de `FreeLibrary` nem demonstração de redução da memória privada por recarga. A medição anterior de retenção de módulos
permanece uma pendência. Isso avança o ciclo de vida dentro do Core, mas não encerra a etapa 4 nem aprova distribuição.

O modo de processos separados também passou com ESP32 e STM32F405 na mesma sessão, incluindo pausa, recarga e encerramento.
Os hashes dos logs e as contagens de criação/saída/retorno foram anexados ao resultado, incluindo o caso de Core novo com DLL
antiga (sem saída cooperativa). Esse caminho de compatibilidade não foi apresentado como teardown completo.

### Propriedade dos leitores e drenagem experimental de RCU [C, M]

A inspeção mostrou que o construtor RCU da DLL registrava a thread de IPC que chama `LoadLibrary`, embora o laço principal
rode em outra thread. `stage_rcu_exit.py` compõe o passo de fibra e corrige essa associação: `lqemu_set_fiber`, chamado pela
thread do loader, remove seu leitor; `lqemu_main` registra o leitor da thread principal antes de inicializar/executar o QEMU e o
remove antes de retornar. Uma marca TLS confere registros/remoções balanceados. O fonte RCU mantém os avisos upstream; este
passo não substitui nem reclassifica sua implementação/licença.

A thread de callbacks passa a ser joinable no perfil Windows de biblioteca. **Por padrão permanece viva.** A opção de
desenvolvimento `LASECSIMUL_LQEMU_RCU_STOP=1` permite drenar e juntar essa thread depois que o laço de E/S retorna e a vCPU está
quiescente, incluindo firmware que nunca executou a primeira instrução. A verificação recusa leitores registrados fora da
thread principal e da própria thread de callbacks. Durante o join a BQL é liberada, permitindo concluir os callbacks.
O consumidor drena também callbacks publicados pelos próprios callbacks antes de sair, remove seu leitor e termina normalmente.
Uma publicação depois do join dispara uma asserção de lifecycle, em vez de deixar uma fila sem consumidor.

Com `LASECSIMUL_LQEMU_RCU_SELFTEST=1`, quatro cadeias de 32 callbacks são enfileiradas na entrada da drenagem; cada callback
publica o próximo. O código confere **128 callbacks concluídos** antes da junção. O fixture de seis recargas passou em
**31 verificações**, incluindo parada em execução/pausa, firmware nunca iniciado, junções com `pending=0`, callbacks recursivos
e encerramento final da sessão pausada. A mesma candidata com a opção de junção desligada passou nas 17 verificações normais.
Resultados em `engine/benchmarks/results/2026-12-17-{rcu-recursive-callback-exit,rcu-exit-default-mode}.json`.

**56/56 comparações de firmware passaram**, sete rodadas por binário nos quatro casos, início zero, fibra confirmada e linhas
completas idênticas. A referência preservada é a DLL do passo anterior de saída cooperativa. A campanha compara a execução
do firmware; a prova da junção vem do fixture dedicado, pois os helpers diferenciais terminam seu Core ao finalizar a coleta.
O inventário final confirmou alterações somente em `util/rcu.c`, `tcg-accel-ops-rr.c`, `lqemu-dll.c` e nos dois arquivos de hooks
novos, sem entradas mais recentes que os objetos nem depfiles extras ausentes. `version.rc_version.o` continua sem origem no
banco de compilação. O compositor registra hashes em `.lqemu-rcu-exit.json` e deve ser usado por último nos arquivos sobrepostos.

`verify_rcu_exit.py` cruzou Core/DLL, fontes/inclusões, inventário e as duas campanhas. Evidência em
`engine/integration/qemu-static/results/2026-12-17-rcu-exit.json`. HAL sob relógio racional com a opção de junção ativa, regressões
diretas de GDB e os 14 testes do motor passaram. Nenhum binário foi promovido.

**Limite:** a junção permanece experimental e desligada por padrão. Estes testes não demonstram encerramento de todos os
produtores tardios, callbacks `atexit`, dispositivos ou liberação de RAM/TCG; não aprovam `FreeLibrary` nem redução de memória
privada por recarga. O módulo continua carregado. As pendências de cleanup integral e das demais etapas permanecem abertas.

### Liberação experimental do cache executável TCG [C, M]

O perfil Windows reserva o cache de código com `VirtualAlloc` e não tinha um caminho de liberação. A composição
`stage_tcg_exit.py` acrescenta hooks de preparação em `tb-maint.c`, retirada de JIT em `tcg.c` e liberação em `region.c`, mantendo
os avisos upstream e registrando hashes em `.lqemu-tcg-exit.json`. Requer as opções de desenvolvimento
`LASECSIMUL_LQEMU_RCU_STOP=1` e `LASECSIMUL_LQEMU_TCG_RELEASE=1`, ambas ainda desligadas por padrão.

A preparação só roda depois da quiescência da vCPU e da verificação de propriedade dos leitores RCU. Ela invalida caches de
saltos, hash/tabelas de traduções e árvores de regiões pelo caminho normal de flush; depois, a drenagem RCU conclui o trabalho
diferido. Somente após o join são retirados os metadados da interface JIT, liberado o ELF auxiliar do depurador e liberada a
reserva executável com `VirtualFree(..., MEM_RELEASE)`. As árvores precisam estar vazias e as referências de código nos
contextos são limpas. Os próprios contextos e demais recursos do MCU ainda não são todos destruídos.

A matriz de opções passou em seis recargas por combinação: modo padrão (17 verificações), pedido de TCG sem RCU (23, sem
liberação), RCU sem TCG (31, com callbacks recursivos) e ambos ativos (39). O último inclui cache liberado na partida que nunca
executou instruções, nas seis recargas e no encerramento final pausado. Resultados em
`engine/benchmarks/results/2026-12-17-tcg-{code-exit,exit-default-mode,exit-without-rcu,exit-rcu-only}.json`.

`stm32-library-memory.mjs` mediu o mesmo Core em cinco partidas/paradas por versão. A referência já junta RCU, isolando a
mudança do cache. Cada candidata liberou **134.217.728 bytes (128 MiB)**, com queda correspondente de memória privada observada.

| Medida no Core | Referência | Cache liberado |
|---|---:|---:|
| Privada após a quinta instância parada | 738,1 MiB | 95,9 MiB |
| Crescimento da primeira à quinta parada | 579,6 MiB | 65,9 MiB |
| Threads após cada parada | 6 | 6 |

Dados completos em `engine/benchmarks/results/2026-12-17-tcg-memory-{reference,candidate}.json`, com hashes de Core/DLL,
private bytes, working set, estado de RCU e bytes de código liberados por instância. O residual ainda cresce, em cerca de
16,5 MiB por intervalo entre partidas nessa campanha; não é um resultado de ausência de vazamento nem garantia geral de memória.

**56/56 comparações de firmware passaram**, sete rodadas por binário nos quatro casos, início zero e fibra confirmados.
A referência preservada tem o hash da DLL do passo anterior de RCU. O inventário confirmou as mudanças de fonte/inclusão
esperadas, sem entradas mais recentes que os objetos nem depfiles extras ausentes. `version.rc_version.o` permanece sem origem
no banco. `verify_tcg_exit.py` cruzou inventário, hashes de Core/DLL, matriz de opções, lifecycle, diferencial e as campanhas de
memória. Evidência em `engine/integration/qemu-static/results/2026-12-17-tcg-exit.json`.

HAL sob relógio racional com a liberação ativa, recarga e regressões diretas de GDB passaram; os 14 testes do motor continuam
passando. O teste de GDB cobre o depurador guest, não a anexação de depurador nativo ao Core durante a retirada do JIT.
Nenhum binário foi promovido. **Ainda não é seguro concluir o descarregamento da DLL:** faltam contextos TCG, RAM/dispositivos,
produtores tardios, hooks `atexit` e outros recursos. O módulo permanece carregado e as etapas continuam abertas.

Com essa DLL passaram também duas placas com recarga, firmware HAL sob relógio racional e as regressões diretas de GDB. Os logs
confirmam criação da fibra e retorno de `lqemu_main` nas recargas; hashes e contagens foram anexados ao resultado do componente.


### Etapa 7: representação compacta de quadros UART [C, M] (18/12/2026)

O motor próprio de sinais ganhou `engine/signal/include/lqemu/uart.h` e
`engine/signal/src/uart.c`, implementados sem fontes ou cabeçalhos QEMU.
Um quadro contém dados, formato e a origem racional do relógio em ps. Suporta
5–9 bits LSB-first, paridade nenhuma/par/ímpar, linha invertida e 1/1,5/2 bits
de parada. O cursor trabalha em meios bits e conserva a fase entre quadros;
as bordas públicas usam o primeiro ps que não antecede a borda exata.

O consumidor sem instrumento pode utilizar apenas o quadro e sua conclusão.
A consulta de nível e a materialização das transições não alteram o quadro nem
o cursor. Não há alocação, trava, relógio do hospedeiro ou evento interno por
bit. Assim, o fator de velocidade solicitado de 1,00×–3,00× permanece externo
à forma de onda e à frequência virtual da UART.

`engine/tests/uart_signal_test.c` verificou **17.856 combinações** de dados e
formato, paridade, fronteiras de bits, inversão e equivalência entre amostragem
e transições. O teste também executou 256 quadros com/sem observação na fila
própria de eventos: o instante de conclusão e a fase seguinte foram iguais.
Cem mil quadros 8N1 consecutivos a 115.200 baud concordaram com o avanço único
do relógio racional, sem arredondamento acumulado por quadro. Foram cobertos
período com divisor, origem não zero, fase fracionária, argumentos inválidos
e estouro de tempo sem alteração parcial do cursor/quadro.

**Validação:** compilação Release MSVC e suíte CTest **20/20** aprovadas;
o novo teste também passou com GCC C11 `-Wall -Wextra -Werror`.

**Limite:** o componente ainda não está ligado à USART da DLL, ao Core ou aos
instrumentos reais. Não há recepção/decodificação, colisões, break ou mudança
de formato/roteamento durante um quadro. Nenhum binário QEMU foi alterado ou
promovido neste passo; ele não conclui a etapa 7 nem comprova 3,00× no sistema.

### Etapa 7: ligação experimental do quadro UART ao TX real da DLL [C, M]

`stage_uart.py` instala o motor próprio no início de transmissão da USART
STM32F2/F4. O modo `LASECSIMUL_LQEMU_UART=rational` deriva o período exato de
meio bit do clock/divisor BRR (incluindo OVER8), em vez de arredondar cada bit
para ns. O timer TX recebe o teto em ns do fim racional do quadro; o próximo
quadro consecutivo conserva a fase. Reset limpa o cursor. O modelo USART
existente mantém seus avisos permissivos originais: este passo não constitui
remoção de outra dependência GPL-2.0-only. Os novos fontes são GPL-3.0-or-later.

O motor passou a suportar também 0,5 bit de parada, usado pelo formato do
periférico. A suíte isolada agora cobre **23.808 combinações**. O modo padrão
permanece anterior, sem mudança no protocolo/ABI do Core. O manifesto
`.lqemu-uart-signal.json` registra fontes, arquivos instalados e commit base;
o instalador é idempotente e recusa modificações não registradas.

Com `LASECSIMUL_LQEMU_UART_TRACE=<arquivo>`, o TX real publica quadros e
transições JSONL; sem essa variável não materializa bordas nem faz I/O de
instrumentação. Seis recargas dentro do Core passaram nas **109 verificações**
de firmware/memória, produzindo **708 quadros, 4.320 bordas, 606 origens com
fase fracionária e 702 conferências de continuidade**. A reconstrução dos
quadros reproduziu integralmente a saída das seis execuções do firmware.

`verify_uart.py` conferiu os prazos/transições com `Fraction` independente do
motor C, além dos hashes de Core/DLL/firmware/trace, modo ativo no relatório,
manifesto e inventário compilado. Resultado em
`engine/integration/qemu-static/results/2026-12-18-uart.json`; dados brutos em
`engine/benchmarks/results/2026-12-18-uart-rational-mmio.{json,jsonl}`.
O inventário tem 748 objetos, 747 fontes e 727 inclusões, sem entradas mais
novas que os objetos nem depfiles extras ausentes. `version.rc_version.o`
continua sem origem no banco de compilação.

O padrão desligado passou **56/56 comparações** contra a DLL preservada antes
deste passo, com início zero e fibra confirmados. Porém, a campanha diagnóstica
do modo racional **falhou temporalmente nas duas rodadas** do caso 1: os bytes
mantiveram `erros=0`, mas min/max e hashes temporais diferiram de forma repetível.
O fio do Core e o RX ainda usam ns inteiros. Evidência preservada em
`2026-12-18-uart-rational-timing-diagnostic.json`, junto dos demais resultados.

**Não há aceite temporal ponta a ponta:** faltam unificar fio/RX e instrumentos,
validar alterações de formato/roteamento, break, filas e múltiplos emissores.
O modo racional continua experimental/desligado por padrão. Não houve promoção
de binários nem conclusão da etapa 7. MSVC Release, GCC C11 com avisos como
erro e os **20 testes** independentes passaram.

### Etapa 7: fio e amostragem RX racionais no adaptador STM32 [C, M]

O `UartWire.hpp` passou a usar `engine/core/src/time.c` e
`engine/signal/src/uart.c`, compilados em C11 nos adaptadores. No modo
`LASECSIMUL_LQEMU_UART=rational`, o adaptador STM32 calcula o mesmo período de
meio bit que a USART, a partir de BRR/OVER8/PCLK. O quadro congela formato,
inversão, dados e período no início de TX. Os prazos das transições e da
conclusão vêm da origem racional, conservando fase entre quadros consecutivos.
Despacho tardio usa o prazo original, sem mover o quadro para o relógio de
atendimento. O modo padrão e o ESP32 continuam com sua temporização anterior.

No RX, as amostras do start/dados/paridade/stop usam um cursor racional; os
instantes entregues ao Core são os tetos em ns, sem arredondar cada bit antes
de acumulá-lo. Os auxiliares de duração/recepção/IDLE da USART também usam
o período exato. O Core continua com sua fronteira em ns e o modelo de CPU
anterior; esse passo não altera frequência virtual nem o fator 1,00×–3,00×.

O transporte compacto ABI 3.13 só contém períodos inteiros em ns. Para não
publicar uma previsão incompatível, quadros racionais não entram nesse
transporte e o receptor racional recusa suas previsões; os dados continuam
pelas bordas do circuito. A implementação do transporte com fase permanece
pendente, junto do seu aceite de desempenho.

**Validação isolada:** `mcu_adapter_components` passou com MSVC e GCC/G++
(`-Wall -Wextra -Werror`). Foram conferidos **27.648 pares de quadros**
observado/silencioso (55.296 transmissões) com RX, dados/paridade/inversão,
stop de 1/1,5/2 bits e origem não zero. Cada instante de recepção foi comparado
à fórmula racional independente; 512 quadros consecutivos por configuração
conservaram fase. Passaram também mudança de formato/divisor durante TX e
despacho tardio. Os três adaptadores recompilaram, e os contratos ESP32/família
e componentes comuns passaram com as DLLs recém-compiladas.

**Validação real:** sete rodadas por modo nos casos 1, 2, 3 e duas placas deram
**56/56 resultados de firmware idênticos com/sem analisador lógico no PA2**,
com bytes sem erros, instantes/hash dos intervalos iguais, início zero e fibra
confirmados. As duas placas usam a estratégia existente: primeira em fibra,
segunda em processo separado. Essa comparação usa a mesma DLL nos dois modos
de observação, não uma versão legada como oráculo. Em campanha separada, o
modo padrão deu **56/56 comparações iguais à DLL preservada antes do passo**.
Relatórios `2026-12-18-uart-wire-{observer,default-differential}.json`.

Seis recargas com o novo fio e TX racional passaram nas **109 verificações**
de firmware/MMIO/memória. Foram novamente conferidos os 708 quadros e 4.320
bordas reais, com saída completa reconstruída. O verificador cruza os hashes
de adaptador, DLL, Core, firmware, trace e fontes compilados; o resultado é
`engine/integration/qemu-static/results/2026-12-18-uart-wire.json`.
O autoteste funcional de duas placas com recarga também passou.

O diagnóstico contra a temporização legada continua diferente, agora de
forma repetível com o fio racional ligado: relatório
`2026-12-18-uart-wire-timing-diagnostic.json`. Não foi reclassificado como
igualdade à referência; a mudança remove o arredondamento por bit. As provas
acima cobrem consistência racional e independência do observador, não todos
os efeitos de temporização da CPU nem precisão ponta a ponta irrestrita.

**Limites restantes:** transporte compacto com fase, break, pacing de entrada
do monitor, RX com 0,5 stop bit, mudança de formato/roteamento durante RX,
filas e contenção/múltiplos emissores ainda precisam de implementação/aceite.
O modo continua experimental e desligado por padrão. Não houve promoção de
QEMU, aceite de 3,00× nem conclusão da etapa 7 ou das demais etapas do LQEMU.

### Etapa 7: break do fio e entrada racional pelo monitor [C, M]

O break do `UartWire` passou a avançar o mesmo cursor racional de TX pelo
número configurado de bits. Conserva a fase de uma transmissão precedente,
congela a inversão, mantém o prazo virtual mesmo com atendimento tardio e não
publica um byte fictício no monitor TX. A recepção existente reconhece a linha
baixa prolongada como erro de quadro/break. **Esse é o mecanismo comum do fio;
o comando SBK do STM32 ainda não foi implementado na IP/registradores.**

Bytes injetados pelo monitor usam agora outro cursor racional, preservando
fase durante a rajada. Mantêm a espera inicial de segurança do guest. O FIFO
racional é limitado a 128 itens: se estiver cheio, ou o RX físico estiver
ocupado, os bytes continuam na fila de entrada. Um atraso maior que um quadro
reancora a cadência no atendimento, sem descarte/reordenação nem vários bytes
atrasados entregues no mesmo instante. Uma mudança de divisor também reancora
explicitamente. O comportamento anterior permanece no modo padrão.

`mcu_adapter_components` passou em MSVC e GCC/G++ com avisos como erros.
Cobriu duração/inversão do break, flags de erro e recuperação do próximo byte;
4.096 bytes de monitor com atrasos pequenos sem deriva, fila cheia, RX ocupado,
atraso longo e mudança de divisor. Os três adaptadores recompilaram; os
contratos ESP32/família e componentes comuns passaram com as DLLs atuais.

O firmware novo `engine/benchmarks/firmware/stm32/uart_paced.c` recebe diretamente
1.024 bytes na USART1, confere valores/ordem/flags e soma os ciclos DWT entre
as recepções. Com CPU=168 MHz, PCLK2=84 MHz e BRR=729, o oráculo é
`1023 × 729 × 20 = 14.915.340 ciclos`. A interrupção da console e as demais
interrupções ficam desabilitadas durante a medição, evitando perturbação por
SysTick e pela fila de console. `stm32-uart-paced.mjs` injeta a sequência binária,
espera resultados completos, confere o oráculo e registra hashes dos artefatos.

Seis recargas no modo racional sem limite de ritmo produziram **14.915.344
ciclos**, diferença de +4. No modo anterior, as seis deram **14.914.360**,
diferença de -980, preservada como diagnóstico. Nas seis recargas de cada fator
solicitado **1,00×/1,50×/2,00×/2,50×/3,00×**, os desvios ficaram entre -1 e +2
ciclos; não houve erro de dados/flags em nenhuma das rajadas. Esses testes
não medem a taxa efetiva do hospedeiro e não sustentam uma conclusão geral
de aceleração de 3,00×. Os pequenos desvios de extremidade também não foram
reclassificados como igualdade ciclo a ciclo entre todas as execuções.

Com o adaptador final, passaram novamente **56/56 comparações no modo padrão**
e **56/56 com/sem analisador no modo racional**, incluindo duas placas, sete
rodadas, partida zero, fibra e hashes do adaptador. Seis recargas de MMIO
passaram nas 109 verificações e conservaram os mesmos 708 quadros/4.320 bordas.
O autoteste funcional de duas placas passou com entrada pelo monitor, eco,
lockup e reset. A DLL QEMU não mudou neste passo.

`verify_uart.py` recompõe o oráculo BRR e exige todos os fatores, seis recargas,
dados/flags, limites de ciclos e os mesmos Core/DLL/adaptador/firmware; cruza
também os diferenciais, o trace TX e o inventário compilado. Resultado em
`engine/integration/qemu-static/results/2026-12-18-uart-paced.json`, com os
relatórios brutos `engine/benchmarks/results/2026-12-18-uart-paced*.json`.

Continuam pendentes transporte compacto com fase, SBK da IP STM32, RX com
0,5 stop bit, mudanças de formato/roteamento durante RX, contenção e o aceite
completo da etapa 7. Não houve promoção de QEMU nem conclusão das demais etapas.

### Etapa 4: serviços próprios de sockets do hospedeiro no Windows [C, M]

A auditoria ainda encontrava `util/qemu-sockets.c` com a cláusula histórica
GPL-2 catalogada para substituição. `stage_sockets.py` passou a instalar uma
implementação independente GPL-3.0-or-later no perfil Windows da biblioteca,
sem incorporar o texto do fonte anterior. `.lqemu-static-sockets.json` registra
commit base e hashes; a aplicação é idempotente e recusa mudanças desconhecidas.

O serviço cobre resolução/endereços, escolha IPv4/IPv6, TCP e dual stack,
keepalive de conexão, UDP com bind local, sockets Unix nativos, faixa de portas,
endereços locais, descritores e cópia profunda dos endereços legados. A forma
de `socket_uri` foi preservada, inclusive sua apresentação antiga de IPv6.
Os descritores nomeados ainda chamam o monitor existente por tipos opacos;
nenhuma estrutura/cabeçalho do monitor é necessária neste fonte. **Isso não
remove a implementação do monitor da DLL nem resolve sua auditoria.**

Há alterações intencionais de validação: opções desconhecidas e portas
numéricas acima de 65535 são rejeitadas; a referência aceitava alguns desses
casos. Uma falha de validação de descritor numérico emprestado não fecha o
descritor do chamador. Um caminho Unix preexistente só é removido quando seu
reparse tag é AF_UNIX; arquivos comuns são preservados. O resultado anterior
dos casos permissivos foi registrado, sem apresentá-los como contratos iguais.

`sockets-test.c` rodou contra o fonte upstream preservado e o próprio, usando
os objetos QEMU/WinSock reais. Passaram **1.715 verificações na referência** e
**1.729 na candidata**, que inclui os casos estritos adicionais. Foram cobertos
parse/famílias, URI, TCP4/TCP6 bidirecional, keepalive, dual stack, UDP/bind,
Unix/reuso/cleanup, descritores nomeados/numéricos, faixa ocupada, clone profundo,
falha atômica de parse e preservação de ownership. Depois do aquecimento,
100 conexões adicionais mantiveram **118 handles antes/depois** nas duas versões.
`test_sockets.py --reference` recompila o fonte original em objeto separado;
os depfiles de fixture/referência não sobrescrevem os de produção.

Os contratos AIO com sockets reais passaram em leitura parcial, substituição
e remoção de callbacks, 64 sockets mais notificador e 100 vidas com **133 handles
estáveis**. As cinco regressões diretas do GDB passaram com a nova DLL, incluindo
MPU de 32 bytes, instrução indefinida, banco DBGMCU, storage próprio e bit-band.
Esses testes são do depurador do guest, não do depurador nativo/JIT do Core.

O diferencial passou **56/56 execuções**, sete rodadas por binário nos casos
1/2/3/duas placas, com partida zero e fibra confirmadas. A referência é a DLL
preservada antes da troca de sockets. Seis recargas passaram também nas **109
verificações** de firmware/MMIO/memória. Relatórios brutos em
`engine/benchmarks/results/2026-12-18-sockets*.json`.

O inventário final tem 748 objetos, 747 fontes e 727 inclusões, sem entradas
mais novas que os objetos ou depfiles extras ausentes. Comparado ao inventário
anterior, **somente `util/qemu-sockets.c` mudou de fonte**. O objeto ligado
corresponde ao fonte próprio, sem a cláusula histórica e com SPDX
GPL-3.0-or-later. `version.rc_version.o` segue como objeto sem origem no banco
de compilação. `verify_sockets.py` cruzou manifesto, fontes/objeto, contratos,
DLL/Core, AIO, recargas e diferencial; também executou o GDB real. Resultado em
`engine/integration/qemu-static/results/2026-12-18-sockets.json`.

O serviço é do hospedeiro e não altera relógios virtuais, períodos UART nem
o fator solicitado de 1,00×–3,00×. Não foi feito benchmark de ganho de desempenho.
O perfil continua restrito a Windows; não há aceite POSIX, liberação integral
da instância ou aprovação da biblioteca inteira. Memória, monitor, migração,
dependências indiretas e as demais etapas continuam abertas. Nenhum binário
QEMU foi promovido.

### Etapa 4: exclusão do console HMP e suas unidades dedicadas [C, M]

`stage_no_hmp.py` compõe a ponte de memória/lifecycle e remove das listas
Meson 21 unidades dedicadas ao console textual; 20 delas estavam efetivamente
ligadas no perfil Cortex-M medido (PCI já não estava). Saíram parser, tabelas,
comandos de monitor e fachadas HMP de áudio, blocos, rede, chardev, migração,
máquina, QOM, estatísticas, trace, UI e runstate. O núcleo do monitor e QMP
continua ligado, assim como funções HMP presentes em arquivos mistos.

O GDB deixou de criar seu terminal HMP interno. Seus comandos de execução,
registradores, memória, breakpoints e passo continuam pelo protocolo de
depuração; o comando RSP `qRcmd` responde como não suportado. Pedir um console
HMP na linha de comando ou usar `human-monitor-command` no QMP produz erro
explícito. A biblioteca não oferece um console vazio que simule sucesso.

Duas unidades GPL-3.0-or-later próprias fornecem a rejeição explícita e a
seleção de CPU ainda utilizada por QMP/NMI. O cabeçalho `monitor/hmp.h` antigo
foi substituído por declarações próprias necessárias aos sete consumidores
mistos restantes. As estruturas internas do núcleo do monitor não foram
reescritas ou reclassificadas. O manifesto `.lqemu-no-hmp.json` registra
fontes/saídas e exclusões; reaplicações usam a árvore upstream e produzem a
mesma seleção. O compositor deve ser aplicado por último nos arquivos comuns.

Durante a regeneração Meson, o prefixo histórico `/qemu` foi recusado no
Windows. A configuração foi refeita com prefixo absoluto `C:/qemu` e os
diretórios relativos originais; o primeiro uso de caminhos absolutos Windows
também gerou nomes errados de cabeçalhos trace e foi corrigido antes do build
aceito. O perfil final recompilou e ligou sem esses erros. Nenhum desses
builds intermediários foi tratado como candidato validado.

**Inventário:** 728 objetos, 727 fontes e 726 inclusões, contra 748/747/727
da referência. Saíram os **20 fontes HMP antes ligados** e dois stubs de
definições de monitor que deixaram de ser puxados; entraram as duas unidades
próprias. Além disso, mudaram somente os fontes de ligação GDB, registro TCG
de comandos e a entrada QMP HMP. Sem entradas mais novas que os objetos ou
depfiles extras ausentes; `version.rc_version.o` segue sem origem no banco.

**Validação:** `test_no_hmp.py` conferiu a recusa de HMP e seis comandos QMP
de capabilities/status/reset/quit; a suíte existente de ações passou **117
comandos** tanto na referência como na candidata. O novo caso GDB manda
`monitor info registers`, confere a recusa e executa um store/passo/leitura
de RAM na mesma conexão; passaram também as cinco regressões MPU, exceção,
DBGMCU, storage e bit-band. Essa prova usa o depurador do guest, não depuração
nativa do Core/JIT.

Passaram **56/56 comparações de firmware**, sete rodadas por binário nos casos
1/2/3/duas placas, partida zero e fibra confirmadas. A referência preservada é
a DLL anterior com sockets próprios. Seis recargas passaram nas **109
verificações** MMIO/memória. `verify_no_hmp.py` cruzou inventários, fontes
instalados/compilados, manifesto, DLL/Core, controles, recargas e diferencial,
e executou novamente os seis casos GDB. Evidência em
`engine/integration/qemu-static/results/2026-12-18-no-hmp.json`; relatórios
brutos `engine/benchmarks/results/2026-12-18-no-hmp*.json`.

**Limite:** ainda faltam núcleo do monitor/QMP, funções em arquivos mistos,
migração/bloco e outras dependências auditadas, além das etapas funcionais
pendentes. Não há aceite completo da biblioteca, unload, novo benchmark ou
prova de 3,00×. O passo não altera timestamps virtuais nem o ritmo solicitado.
Nenhum binário QEMU foi promovido.

### Etapa 4: formatação de diagnóstico própria [C, M]

O inventário ainda identificava `util/hexdump.c` com a cláusula histórica
catalogada na auditoria. `stage_hexdump.py` instala um formatador independente
GPL-3.0-or-later, sem texto ou avisos incorporados do fonte anterior. Conserva
a API de diagnóstico, strings com append, hexadecimais minúsculos, espaços de
agrupamento, linhas de 16 bytes, offsets e ASCII imprimível. Nenhum relógio
ou caminho de execução do MCU é alterado.

`hexdump-test.c` comparou os dois formatos com um modelo por posição e
`printf`: tamanhos 0–513, agrupamentos 0–17, append e alocação de strings,
dados binários cobrindo todos os valores de byte e saídas completas/parciais
em arquivo. Passaram **502.178 verificações por versão**, tanto contra o
fonte upstream preservado quanto contra o próprio. Os primeiros executáveis
isolados com GLib estática emitiram um aviso de callback TLS; a prova final
usa a DLL GLib com inicialização normal e passou sem esse aviso. Isso se
restringe ao fixture; a DLL QEMU de produção continua estática.

O perfil recompilou e ligou. O inventário final manteve **728 objetos, 727
fontes e 726 inclusões**, sem entradas mais novas que os objetos ou depfiles
extras ausentes. Somente `util/hexdump.c` mudou em relação à base sem HMP;
o objeto ligado corresponde ao fonte GPL-3.0-or-later e não contém a cláusula
histórica. `version.rc_version.o` continua sem origem no banco de compilação.

Passaram **56/56 comparações de firmware**, sete rodadas por binário nos
casos 1/2/3/duas placas, partida zero e fibra confirmados, contra a DLL
preservada antes da substituição. Passaram também os seis casos de GDB,
autoteste de duas placas com recarga e os 20 testes independentes do motor.
`verify_hexdump.py` cruzou hashes de contratos, fontes instalados/compilados,
inventário e campanha diferencial. Evidência em
`engine/integration/qemu-static/results/2026-12-18-hexdump.json`, com os
relatórios brutos `engine/benchmarks/results/2026-12-18-hexdump-*.json`.

O aceite vale para esse formatador. Núcleo do monitor/QMP, migração, memória
e outras dependências auditadas continuam pendentes, assim como os aceites
funcionais restantes. Não há novo benchmark, promoção de binários ou prova
de velocidade efetiva de 3,00× do sistema inteiro.

### Etapa 4: exclusão dos transportes de migração por socket/FD/exec [C, M]

`stage_no_migration_transport.py` remove `migration/exec.c`, `migration/fd.c`
e `migration/socket.c` das listas Meson do perfil MCU. Seus três cabeçalhos
foram substituídos por declarações próprias GPL-3.0-or-later. Uma unidade
própria de rejeição preserva as fronteiras ainda referenciadas pelo código
retido, sem abrir sockets, descritores ou comandos externos. Uma chamada
interna tardia para criar canal multifd é tratada como erro de lifecycle,
não como conclusão assíncrona bem-sucedida.

Os pontos QMP de início, entrada, recuperação e início de postcopy, além do
caminho interno de entrada CLI, rejeitam a solicitação antes de alterar o
estado da migração. `migration/migration.c` conserva seus avisos upstream;
as guardas não o transformam em implementação própria nem removem sua
pendência de auditoria. Permanecem VMState, máquina de estados, transporte
por arquivo, TLS, canais, multifd e outros componentes ainda referenciados.

O instalador é aplicado depois do perfil sem HMP, com manifesto
`.lqemu-no-migration-transport.json` e recusa de alterações desconhecidas.
Foi reaplicado sem mudar os outputs. A regeneração Meson usou novamente
diretórios relativos e prefixo Windows explícito, conforme o passo anterior.

**Inventário:** a biblioteca recompilada tem **726 objetos, 725 fontes e 726
inclusões**, contra 728/727/726. Saíram exatamente os três transportes; entrou
uma unidade própria. Somente `migration/migration.c` mudou entre os demais
fontes. Os cabeçalhos próprios exec/fd/socket aparecem em 2/2/4 objetos,
respectivamente. Não há entradas mais novas que seus objetos nem depfiles
extras ausentes; `version.rc_version.o` permanece sem origem no banco.

**Controles reais:** `test_no_hmp.py --no-migration` conferiu a recusa explícita
de `-incoming tcp:...` na CLI. Via QMP, foram recusadas **13 solicitações**:
início/entrada/recuperação com URI tcp/fd/exec/file e início de postcopy.
`query-migrate` retornou estado vazio depois delas; capabilities, status,
reset e quit continuaram funcionando. HMP continua indisponível, como no
perfil anterior. A recusa de file é uma guarda de entrada, não prova de que
o fonte do transporte por arquivo já foi excluído.

Passaram **56/56 comparações de firmware**, sete rodadas por binário nos
casos 1/2/3/duas placas, partida zero e fibra confirmados, contra a DLL
preservada antes deste passo. Seis recargas passaram nas **109 verificações**
MMIO/memória; o autoteste funcional de duas placas também passou. Os seis
casos de GDB foram executados, incluindo recusa de HMP seguida por passo,
store e leitura na mesma conexão, além de MPU, exceção, DBGMCU, storage e
bit-band. Esses testes cobrem o depurador guest, não o JIT nativo do Core.

`verify_no_migration_transport.py` cruzou manifesto, fontes/cabeçalhos
instalados e compilados, exclusões no inventário, DLL/Core, controle QMP/CLI,
recargas e diferencial, e repetiu os testes GDB. Evidência em
`engine/integration/qemu-static/results/2026-12-18-no-migration-transport.json`;
relatórios brutos `engine/benchmarks/results/2026-12-18-no-migration-*.json`.

Não há exclusão integral de migração/bloco, aprovação de distribuição,
unload completo nem prova de 3,00×. O passo não altera timestamps virtuais
ou a frequência nominal dos periféricos. As etapas do objetivo permanecem
abertas e nenhum binário QEMU foi promovido.

### Etapa 4: exclusão adicional de arquivo/TLS/canais de migração [C, M]

O perfil sem migração passou a excluir também `migration/file.c`,
`migration/tls.c` e `migration/channel.c`. Não há mais implementação ativa
nesses três fontes na DLL. As fronteiras ainda referenciadas pelo estado
retido reportam indisponibilidade: criação/transferência de arquivo e TLS
falham explicitamente; leitura peek do canal também falha. Entradas internas
sem parâmetro de erro abortam se forem alcançadas após a proibição de início,
sem produzir callback ou sucesso fictício. Não há novas tarefas assíncronas
ou canais abertos pela unidade de rejeição.

O cabeçalho histórico `migration/channel.h` foi substituído por declarações
próprias GPL-3.0-or-later, presentes em quatro objetos. Os cabeçalhos compatíveis
de arquivo e TLS permanecem; este passo não altera sua licença ou autoria.
O instalador existente `stage_no_migration_transport.py` foi ampliado para as
seis exclusões e registra também o commit base. Sua reaplicação produziu o
mesmo hash de manifesto. Continua sendo aplicado após o perfil sem HMP.

**Inventário:** a DLL recompilada tem **723 objetos, 722 fontes e 726
inclusões**, contra 726/725/726 do passo anterior. Saíram exatamente os três
fontes; entre os restantes, mudou somente a unidade própria de rejeição.
Sem entradas mais novas que os objetos ou depfiles extras ausentes;
`version.rc_version.o` continua sem origem no banco. O mapa/inventário não
é tratado como aprovação das outras dependências.

**Validação:** CLI e 13 solicitações de migração via QMP foram recusadas,
mantendo `query-migrate` vazio e controles de status/reset/quit operáveis.
A suíte preservada de ações passou **117 comandos** na referência e na
candidata. Passaram **56/56 comparações de firmware**, sete rodadas por
binário nos casos 1/2/3/duas placas, com partida zero e fibra confirmadas.
A referência é a DLL do passo anterior, que já excluía socket/FD/exec.

Seis recargas passaram nas **109 verificações** de firmware/MMIO/memória,
e o autoteste funcional de duas placas com recarga também passou. Os
20 testes independentes do motor continuaram passando. O verificador exigiu
as seis exclusões no inventário, cabeçalhos compilados, fontes/manifesto,
DLL/Core, controle CLI/QMP, ações, recargas e diferencial; repetiu ainda os
seis casos GDB de recusa HMP seguida por passo/store/leitura, MPU, exceção,
DBGMCU, storage e bit-band. É validação do depurador guest.

Evidência em
`engine/integration/qemu-static/results/2026-12-18-no-migration-channels.json`,
com relatórios brutos `engine/benchmarks/results/2026-12-18-no-migration-channels-*.json`.
Permanecem máquina de estados, VMState/savevm, canal de bloco, multifd,
dirty bitmap, núcleo de monitor/QMP e outras dependências auditadas.
Não há exclusão completa de migração, unload, benchmark de desempenho ou
aceite de 3,00×. O tempo virtual permanece inalterado neste passo; as demais
etapas continuam abertas e nenhum binário QEMU foi promovido.

### Etapa 4: exclusão da persistência e dos jobs de snapshot [C, M]

`stage_no_snapshot.py` retira `migration/channel-block.c` da lista de fontes
e a inclusão de `channel-block.h` em savevm. Remove as implementações de
save/load/delete de snapshots, os três drivers de jobs assíncronos e o helper
síncrono que ficou sem consumidores. `migration/savevm.c` passou de 3.554
para 3.010 linhas, preservando avisos upstream e o código de registro/stream
VMState que ainda tem consumidores. **Não é remoção completa de savevm nem
reclassificação de sua autoria/licença.**

Uma unidade independente GPL-3.0-or-later reporta que snapshots não estão
disponíveis no perfil MCU. Nenhum job é criado para simular uma operação
que depois falhará; o erro é devolvido diretamente antes de abrir arquivos
ou modificar estado. As fronteiras de persistência Xen também são recusadas,
sem seu código de abertura/gravação. Esse último caminho não recebeu teste
funcional de Xen, que não integra o perfil Cortex-M.

O instalador é aplicado após o perfil sem transportes; seu manifesto
`.lqemu-no-snapshot.json` confere inputs/outputs, recusa alterações desconhecidas
e permaneceu idêntico na reaplicação. O build inicial identificou um helper
estático sem uso após a exclusão; ele foi retirado antes da compilação final.

**Inventário:** 723 objetos, 722 fontes e 725 inclusões. A contagem de objetos
não mudou: saiu o canal de bloco e entrou a unidade própria. O cabeçalho do
canal também deixou as inclusões compiladas; savevm é o único outro fonte
alterado em relação à base anterior. Sem inputs mais novos que objetos ou
depfiles extras ausentes; `version.rc_version.o` continua sem origem no banco.

**Validação real:** `-loadvm missing` foi recusado pela CLI com erro explícito.
Os três comandos QMP de salvar/carregar/apagar snapshot foram recusados e
`query-jobs` permaneceu vazio. As 13 recusas de migração anteriores continuam
funcionando, com `query-migrate` vazio; status/reset/quit continuam operáveis.
O relatório tem 24 respostas QMP, incluindo negociação e a recusa HMP.

Passaram **56/56 comparações de firmware**, sete rodadas por binário nos casos
1/2/3/duas placas, com início zero e fibra confirmados. A referência é a DLL
anterior, já sem transportes/canais de migração. Seis recargas passaram nas
**109 verificações** de MMIO/memória e o autoteste funcional de duas placas
com recarga também passou. O verificador cruzou fontes instalados/compilados,
exclusão do canal e dos jobs, DLL/Core, controles, recargas e diferencial;
executou novamente os seis casos GDB, incluindo MPU, exceção e memória própria.

Evidência em `engine/integration/qemu-static/results/2026-12-18-no-snapshot.json`;
relatórios brutos `engine/benchmarks/results/2026-12-18-no-snapshot-*.json`.
Permanecem registro/stream de VMState, máquina de estados, multifd, dirty bitmap,
núcleo de monitor/QMP, memória e demais dependências auditadas. O perfil ainda
não conclui a etapa 4 nem o objetivo completo. Não há novo benchmark,
unload, promoção de binários ou aceite da velocidade efetiva de 3,00×.

### Etapa 4: composição reproduzível dos estágios sobrepostos [C, M]

Os instaladores de memória/lifecycle, exclusão HMP, transportes de migração e
snapshots alteram arquivos em comum. A sequência individual exigia versões
intermediárias específicas e dificultava atualizar uma camada depois de outra.
As funções de geração foram separadas das gravações, e
`stage_mcu_profile.py <worktree>` agora calcula o conjunto final em uma única
entrada, com ordem de composição explícita. Os patches C instalados não mudaram.

O compositor faz preflight de **todos os arquivos** antes de gravar qualquer
um. Aceita somente o upstream, outputs conhecidos pelos manifestos ou o
resultado final exato; uma edição desconhecida, mesmo no último arquivo do
plano, impede escritas nos anteriores. O modo `--check` apenas recompõe e
confere: exige arquivos completos e exatamente iguais ao perfil atual, sem
aceitar uma versão antiga conhecida. Não se afirma rollback caso haja falha
do sistema de arquivos durante a gravação posterior ao preflight.

O manifesto `.lqemu-mcu-profile.json` contém commit, hashes dos fontes do
projeto, **60 outputs e 28 entradas de exclusão** (algumas já não eram ligadas
no perfil Cortex-M). Os estágios independentes de registro, clock, AIO, UART,
sockets e outros continuam pré-requisitos da compilação integral. A nova
entrada resolve a composição dos arquivos sobrepostos, sem redefinir o
conjunto inteiro de pré-requisitos como concluído.

**Validação:** três testes cobrem conflito tardio sem gravações parciais,
arquivo ausente e versão intermediária em `--check`, e aceitação de upstream
com CRLF e hashes conhecidos. Entraram no CTest; o motor passou **21/21 testes**.
Em uma cópia local criada com `git clone --shared --no-checkout`, sem nenhum
manifesto de estágio, o compositor produziu os mesmos 60 outputs e o mesmo
manifesto da árvore ativa. Essa reprodução usa os objetos Git locais; não
é uma nova compilação completa nem teste de instalação em máquina limpa.

`verify_mcu_profile.py` recompôs o plano atual, conferiu todos os outputs
instalados, os **43 outputs presentes nas fontes/inclusões compiladas**, as
exclusões no inventário e os hashes de DLL/executável/Core. Os três binários
permaneceram idênticos aos do aceite de snapshots anterior; por isso o resultado
reutiliza aquela evidência funcional e declara essa reutilização explicitamente.
Não foi anunciada outra campanha de 56 execuções para uma mudança só de staging.

Evidências em
`engine/integration/qemu-static/results/2026-12-18-mcu-profile.json` e
`engine/integration/qemu-static/results/2026-12-18-mcu-profile-reproduction.json`.
Os instaladores individuais permanecem disponíveis para etapas históricas;
para atualizar o perfil atual deve-se preferir a entrada composta. Não houve
alteração de tempo virtual, aceite adicional de 3,00×, promoção de binários
ou conclusão das demais dependências/etapas do LQEMU.

### Etapa 4: exclusão do estado de migração de dirty bitmaps de bloco [C, M]

O compositor passou a excluir `migration/block-dirty-bitmap.c`, que ainda
constava com a cláusula histórica catalogada na auditoria. O antigo estado
de migração não é mais criado: a unidade própria GPL-3.0-or-later não registra
handler VMState, não inicializa mutex/listas e não percorre ou serializa
bitmaps. As chamadas de inicialização/retomada/cancelamento ainda feitas
pelo código retido tornam-se operações sem estado para esse componente
excluído. Não simulam uma migração concluída; o início da migração continua
recusado pelos pontos de entrada do perfil.

Pedidos de mapeamento não vazio são recusados explicitamente, enquanto a
lista vazia é válida. O teste QMP consultou parâmetros, aplicou uma lista
vazia, consultou novamente, tentou um mapeamento com nó/bitmap e conferiu
outra vez: o pedido foi rejeitado e os parâmetros permaneceram iguais aos
anteriores à tentativa. Nenhum parâmetro alheio ao mapeamento mudou. Essa
campanha contém 29 respostas, junto das recusas de HMP/migração/snapshots
e dos controles preservados. Não é teste das APIs gerais de bitmap de bloco,
que continuam presentes e fora do escopo dessa exclusão.

**Inventário:** continuam 723 objetos, 722 fontes e 725 inclusões. Saiu
exatamente `migration/block-dirty-bitmap.c` e entrou a unidade própria;
nenhum outro fonte instalado mudou. Sem inputs mais novos que seus objetos
ou depfiles extras ausentes. A composição atual contém **61 outputs e 29
entradas de exclusão**, e `--check` conferiu os arquivos completos sem escrita.

Passaram **56/56 comparações de firmware**, sete rodadas por binário nos casos
1/2/3/duas placas, partida zero e fibra confirmados, contra a DLL anterior.
Seis recargas passaram nas **109 verificações** de MMIO/memória; o autoteste
funcional de duas placas e os **21 testes** do motor também passaram.
O aceite runtime conferiu controles CLI/QMP, ausência de jobs/estado de
migração e repetiu os seis casos GDB de execução/memória do guest.

`verify_mcu_profile.py` cruzou a recomposição, outputs compilados, ausência
do fonte antigo, licença da unidade própria, DLL/executável/Core, evidência
runtime da nova DLL e o relatório QMP de mapeamentos. Essa rodada executou
uma nova campanha de firmware, pois a DLL mudou; somente a verificação final
de composição reutiliza a evidência recém-produzida para os mesmos binários.
Resultados em
`engine/integration/qemu-static/results/2026-12-18-no-dirty-bitmap{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-no-dirty-bitmap-*.json`.

Permanecem a máquina de estados de migração, registro/stream VMState, multifd,
monitor/QMP, memória e outras dependências auditadas. Não há conclusão da
etapa 4, benchmark novo, unload completo ou aceite de 3,00×. O passo não
altera o tempo virtual e nenhum binário QEMU foi promovido.

### Etapa 4: exclusão de multifd do perfil MCU [C, M]

Foram retirados `migration/multifd.c`, `multifd-nocomp.c`, `multifd-zlib.c`
e `multifd-zero-page.c`. A unidade própria `no-multifd.c`, GPL-3.0-or-later,
não cria workers, filas ou codecs. As fronteiras retidas recusam trabalho;
operações internas que exigiriam workers abortam em vez de anunciar sucesso.
Os codecs opcionais já desativados nesta configuração Windows não constituem
uma exclusão global de outras configurações. O cabeçalho multifd antigo permanece.

`qmp_migrate_set_capabilities` valida todo o pedido antes de alterar capacidades:
uma tentativa conjunta de ativar xbzrle e multifd é recusada sem alterar nenhuma.
Consultas antes/depois e a desativação explícita de multifd passaram, em campanha
de 29 respostas QMP. A chamada direta de cada função interna não foi testada.

O inventário passou de **723 para 720 objetos**, com **719 fontes e 725 inclusões**.
Saíram exatamente os quatro fontes e entrou a unidade própria; `options.c`
recebeu a recusa antecipada. A composição contém **63 outputs e 33 entradas
de exclusão**, com 46 outputs compilados conferidos pelo verificador.

Passaram as **56 comparações de firmware**, seis recargas com **109 verificações**,
os seis casos GDB, o autoteste de duas placas e os **21 testes** do motor.
O verificador cruzou os hashes dos binários, inventário, recomposição e controles
de multifd e dirty bitmap. Evidências em
`engine/integration/qemu-static/results/2026-12-18-no-multifd{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-no-multifd-*.json`.

Continuam pendentes máquina de estados/stream VMState, dependências auditadas,
integração completa ao Core e demais etapas. O requisito transversal de
**1,00×/1,50×/2,00×/2,50×/3,00×** permanece: esta exclusão preserva o tempo
virtual, mas não mede a aceleração efetiva nem conclui o aceite de 3,00×.
Nenhum binário foi promovido.

### Etapa 4: exclusão da administração de display remoto [C, M]

Foi excluído `ui/ui-qmp-cmds.c`, com a cláusula histórica da auditoria.
A unidade própria GPL-3.0-or-later `no-display-control.c` recusa administração
de senhas, recarga/atualização de display e informações de migração de clientes.
O helper de entrada de cliente SPICE retorna erro sem consumir o descritor.
Fronteiras VNC/DBus e screendump também têm recusa condicional no fonte próprio,
mas esses recursos não estão habilitados na configuração Windows medida e
não tiveram validação runtime nesta rodada. O vídeo do circuito no Core
não usa esses comandos; a infraestrutura de console/input antiga permanece.

`include/monitor/qmp-helpers.h`, antes marcado GPL versão 2, foi substituído
por declarações independentes GPL-3.0-or-later, com guarda de inclusão e sem
estado. Seus três consumidores foram recompilados. O inventário confirmou
a troca de um fonte, sem mudança dos demais fontes, e duas inclusões DBus
a menos: **720 objetos, 719 fontes e 723 inclusões**, sem inputs mais novos
ou depfiles extras ausentes. São **66 outputs e 35 entradas de exclusão**.

O teste QMP recebeu recusa explícita nos cinco comandos disponíveis e passou
em status/reset/quit posteriores, totalizando **32 respostas**. Passaram
**56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas e **21 testes** do motor. Os controles
anteriores de migração/snapshots/dirty bitmap/multifd/QOM foram repetidos.
O verificador cruzou a recomposição, os outputs compilados e hashes dos
binários com as evidências runtime. Resultados em
`engine/integration/qemu-static/results/2026-12-18-no-display{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-no-display-*.json`.

Ainda permanecem fontes e cabeçalhos auditados, a integração completa ao Core
e o aceite das demais etapas. O passo não altera timestamps ou o fator de
ritmo solicitado, não comprova 3,00× e não promove binários.

### Etapa 4: controle central próprio do MCU [C, M]

`monitor/qmp-cmds.c`, com a cláusula histórica da auditoria, saiu da ligação.
`mcu-control.c`, independente GPL-3.0-or-later, fornece consulta de nome,
pausa, retomada, encerramento e registro das listas de comandos QMP. A
negociação de capacidades continua obrigatória. O registro de device_add
permanece; as recusas de HMP e demais interfaces excluídas continuam nas
unidades próprias. A entrada de clientes externos é recusada antes de
buscar/consumir descritores; isto também exclui a antiga entrada de clientes
de chardev pelo comando add_client, sem remover os chardevs existentes.

A retomada conserva as fronteiras dos backends antigos para limpar estados
de erro e ativar blocos, e as verificações de dump/reset/suspensão/migração.
Esses estados excepcionais e a recuperação de erros de mídia não foram
exercitados nesta campanha MCU. Nenhuma aprovação de bloco geral decorre dela.

Um guest nomeado, com firmware carregado, passou por três ciclos stop/cont/stop,
com query-status confirmando pausa/execução/pausa em cada ciclo. Query-name
retornou o nome configurado, add_client foi recusado explicitamente e quit
encerrou o processo. São **44 respostas** nessa campanha de controle.

O inventário confirmou somente a troca de fonte: **720 objetos, 719 fontes,
723 inclusões**, sem inputs mais novos ou depfiles extras ausentes. São
**66 outputs e 36 entradas de exclusão**. Os **49 outputs compilados** foram
cruzados com a composição e a evidência runtime dos mesmos binários.
Passaram **56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas e **21 testes** do motor. Os controles
das exclusões anteriores foram repetidos na nova DLL.

Resultados em `engine/integration/qemu-static/results/2026-12-18-mcu-control{,-runtime}.json`
e dados brutos `engine/benchmarks/results/2026-12-18-mcu-control-*.json`.
A detecção da cláusula histórica ainda encontra `migration/migration.c`,
`system/memory.c` e dois cabeçalhos; isto não substitui a auditoria de todas
as licenças/dependências. A integração completa ao Core e as demais etapas
continuam abertas. Pausa/retomada são suporte ao requisito de velocidades,
mas este teste não mede taxa efetiva, continuidade temporal em todos os fatores
nem aceite de 3,00×. Nenhum binário foi promovido.

### Etapa 4: fronteiras de plataforma sem cabeçalhos históricos no Windows [C, M]

`raw-aio.h` saiu dos consumidores Windows: os dois backends permissivos
`file-win32.c`/`win32-aio.c` incluem `block/mcu-file-aio.h`, independente
GPL-3.0-or-later, com as operações de leitura/escrita/flush e declarações
Windows necessárias. O backend IOCP e o backend por threads continuam antigos;
não houve reescrita do seu processamento. A máscara de operações da fronteira
própria contém somente essas três operações usadas pelos consumidores atuais.
`util/async.c` inclui o cabeçalho antigo apenas fora de Windows. `system/vl.c`
inclui `seccomp.h` somente com CONFIG_SECCOMP, já desativado neste perfil.
Outras plataformas continuam fora deste aceite, incluindo seus cabeçalhos antigos.

O teste novo `test_file_backend.py` cria arquivos temporários, copia **256 KiB**
de padrão não uniforme com blockdev-backup, aguarda conclusão sem erro, fecha
os nós e encerra o processo. Confere origem e destino byte a byte. Passou
na referência e na candidata, tanto com **aio=threads** quanto com
**aio=native e cache.direct=true** (IOCP). Isso cobre leitura/escrita/ciclo
de vida desses caminhos, sem afirmar cobertura de todos os comandos de bloco,
erros de mídia ou plataformas.

O inventário confirmou mudanças somente nos quatro consumidores mencionados,
saída dos dois cabeçalhos históricos e entrada da fronteira própria em dois
objetos: **720 objetos, 719 fontes e 722 inclusões**, sem inputs mais novos
ou depfiles extras ausentes. A busca específica pela cláusula histórica não
encontra mais cabeçalhos incluídos, mas ainda encontra fontes de migração e
memória; não é prova de eliminação de todas as dependências GPL-2.0.
São **71 outputs, 54 compilados, e 36 entradas de exclusão** na composição.

Passaram **56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas e **21 testes** do motor. Os controles
das exclusões e os três ciclos de pausa/retomada foram repetidos na nova DLL.
O verificador cruzou essas evidências e os dois modos de I/O com o inventário,
recomposição e hashes dos binários.
Resultados em `engine/integration/qemu-static/results/2026-12-18-platform-headers{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-platform-headers-*.json`.

O passo não altera o tempo virtual nem mede a velocidade efetiva. Integração
completa ao Core, dependências restantes e aceite dos fatores até 3,00×
continuam pendentes. Nenhum binário foi promovido.

### Etapa 4: exclusão da máquina de estados ativa de migração [C, M]

`migration/migration.c`, com a cláusula histórica da auditoria, saiu da DLL.
`no-migration-state.c`, independente GPL-3.0-or-later, conserva uma instância
QOM de parâmetros e um estado incoming vazio para os consumidores retidos.
Não cria workers de migração, semáforos de retorno/postcopy, árvore de pedidos
de páginas ou array de descritores remotos. Mantém dois mutexes do estado
outgoing, parâmetros/propriedades e inicialização antiga de RAM VMState e
timers de throttle, que continuam como dependências a tratar.

Entradas de migração/recuperação/postcopy/pausa/continuação são recusadas;
query-migrate retorna estado vazio e cancelamento inativo é aceito. Consultas
de atividade/postcopy retornam inativo. APIs internas que só seriam legais
em workers ativos abortam ou retornam erro, sem fabricar progresso. Essas
fronteiras de abort não foram invocadas diretamente nesta campanha.

Registros de bloqueio não precisam de listas adicionais, pois toda migração
já é indisponível. A propriedade das mensagens de erro e a recusa com
only-migratable foram preservadas. Callbacks de migração ficam dormentes;
uma tentativa de despachar eventos é recusada e não chama observadores.
O estado incoming vazio é liberado no encerramento; o QOM outgoing também
é liberado. Isso não conclui teardown/unload da biblioteca.

O fixture `migration-state-test.c` é ligado com o conjunto completo de objetos
do MCU, substituindo somente o main do teste. Passou em **151 verificações**:
estado/recursos vazios, consultas, recusas, cancelamento inativo, 64 ciclos de
propriedade de erros de bloqueio, only-migratable, callbacks, preservação do
primeiro erro e encerramento normal. O verificador cruza os hashes do fixture,
objeto de estado e DLL. Não é teste da migração ativa, que este perfil exclui.

O inventário confirmou somente a troca de fonte: **720 objetos, 719 fontes,
722 inclusões**, sem inputs mais novos ou depfiles extras ausentes. São
**71 outputs, 54 compilados, e 37 entradas de exclusão**. Passaram
**56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas e **21 testes** do motor. Os controles
anteriores e as cópias reais por threads/IOCP foram repetidos na nova DLL.

Evidências em `engine/integration/qemu-static/results/2026-12-18-no-migration-state{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-no-migration-state-*.json`.
A busca pela cláusula histórica específica agora encontra apenas
`system/memory.c` entre os fontes ligados. Cabeçalhos GPL-2.0 de migração,
VMState/stream, modelos de memória e outras dependências ainda permanecem;
essa busca não é o aceite completo de licenças. A integração ao Core e o
aceite das demais etapas continuam abertos. O passo não muda tempo virtual,
não mede 3,00× e não promove binários.

### Etapa 4: exclusão da migração de RAM, cache e throttle [C, M]

Foram excluídos `migration/ram.c`, `page_cache.c`, `xbzrle.c` e
`cpu-throttle.c`. A unidade própria `no-migration-ram.c`, GPL-3.0-or-later,
não registra o handler de migração RAM no VMState, não cria caches/codecs,
filas de páginas, dirty tracking de migração ou timers de throttle. As
chamadas de inicialização retidas são fronteiras sem alocação desses recursos.
O estado próprio anterior recebeu apenas a atualização do comentário de
inicialização; seus parâmetros QOM continuam presentes.

Consultas de tamanho e tamanhos de página percorrem os RAMBlocks retidos
pela API existente, sob sua proteção RCU, preservando a filtragem de blocos.
Hints de páginas livres permanecem sem efeito quando não há migração ativa.
Zerar memória ainda altera somente a faixa pedida. Não foram removidos
RAMBlocks, armazenamento normal, TLB, dirty/code tracking do TCG ou MMIO.
As fronteiras de transferência descartadas retornam erro ou abortam;
os aborts de workers não foram invocados diretamente nesta campanha.

Redimensionar cache XBZRLE é recusado antes de aplicar qualquer parâmetro.
O teste QMP tentou alterar max-bandwidth junto com xbzrle-cache-size e
confirmou a recusa e igualdade integral dos parâmetros antes/depois, em
campanha de **27 respostas**. Consultar os valores de configuração ainda
é permitido, sem criar um cache ou iniciar migração.

O fixture completo passou nas **151 verificações** do estado inativo e,
separadamente, nas **167 verificações** com as fronteiras RAM adicionais:
tamanho/páginas, contadores zerados, tracking/throttle inativos, hints sem
alteração dos bytes, zero limitado à faixa, recusas de cache/fila/descarte,
precopy e postcopy. Esses testes cobrem o perfil MCU inativo, não uma
implementação de migração ou suporte completo a virtio/balloon/hotplug.

O inventário confirmou a saída dos quatro fontes e a entrada da unidade
própria: **717 objetos, 716 fontes e 720 inclusões**. Também saíram
`migration/page_cache.h` e `migration/xbzrle.h` das inclusões. Somente options.c
e o comentário do estado próprio mudaram entre os demais fontes. Sem inputs
mais novos ou depfiles extras ausentes. A composição contém **72 outputs,
55 compilados, e 41 entradas de exclusão**.

Passaram **56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas, I/O threads/IOCP, controles anteriores
e **21 testes** do motor. Evidências em
`engine/integration/qemu-static/results/2026-12-18-no-migration-ram{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-no-migration-ram-*.json`.

Persistem cabeçalhos de migração, postcopy/VMState/stream, memória antiga e
outras dependências auditadas. O passo não conclui a etapa 4, não altera o
tempo virtual e não mede desempenho de 3,00×. A integração completa ao Core
e o aceite de todas as velocidades continuam pendentes; sem promoção de binários.

### Etapa 4: exclusão de postcopy e fronteiras próprias de migração [C, M]

`migration/postcopy-ram.c` saiu da DLL. A unidade própria GPL-3.0-or-later
`no-postcopy.c` mantém o estado em NONE, recusa preparação, descarte, colocação
de páginas, pedidos compartilhados e abertura de canal de preempção. Não cria
workers, fault handlers, canais ou registros de userfaultfd. Cleanup inativo
é aceito; fronteiras internas sem retorno de erro abortam se alcançadas.
Esses aborts não foram invocados diretamente nos testes desta rodada.

Os cabeçalhos GPL-2.0 `include/migration/misc.h` e `blocker.h` foram substituídos
por declarações independentes GPL-3.0-or-later, preservando os identificadores
e valores de enum necessários aos consumidores retidos. O inventário confirmou
o cabeçalho geral em **18 objetos** e o de bloqueios em **9 objetos**, após
recompilação. O cabeçalho central `migration/migration.h` permanece antigo.

O fixture completo passou em **151 verificações** de estado, **167** incluindo
RAM e **185** incluindo postcopy. Os casos adicionais verificam estado NONE,
recusas de inicialização/preparação/placement, cleanup vazio, canais/avisos,
ausência de notificações e preservação dos bytes de destino após recusa de
colocação normal ou zero. A validação não implementa migração ativa nem
aprova APIs gerais de compartilhamento de memória.

O inventário confirmou uma troca de fonte, sem alteração dos demais fontes;
`include/qemu/userfaultfd.h` saiu das inclusões. São **717 objetos, 716 fontes
e 719 inclusões**, sem inputs mais novos ou depfiles extras ausentes.
A composição contém **75 outputs, 58 compilados, e 42 entradas de exclusão**.
Passaram **56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas, I/O threads/IOCP, controles anteriores
e **21 testes** do motor.

Evidências em `engine/integration/qemu-static/results/2026-12-18-no-postcopy{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-no-postcopy-*.json`.
O verificador cruza contratos, fixture, objeto, DLL, exclusão do fonte e
proveniência dos dois cabeçalhos com o aceite runtime atual.
COLO, VMState/stream, o cabeçalho central de migração, memória antiga e outras
dependências continuam presentes. O passo não conclui a etapa 4, não altera
tempo virtual nem mede a aceleração efetiva de 3,00×; sem promoção de binários.

### Etapa 4: exclusão de COLO/failover e recusa comum de capacidades [C, M]

`migration/colo.c` e `colo-failover.c` saíram da DLL. O compositor também
substitui a alternativa `colo-stubs.c` pela unidade própria `no-colo.c`,
GPL-3.0-or-later. Ela mantém modo/failover em NONE, não cria checkpoints,
workers, BHs ou timers, e recusa heartbeat perdido, replicação Xen e checkpoint.
query-colo-status conserva mode/last-mode/reason como none. As fronteiras
internas de workers abortam se alcançadas; esses aborts não foram invocados
diretamente nesta campanha.

A recusa de ativar COLO e multifd passou a existir também no validador comum
`migrate_caps_check`, além da recusa QMP anterior de multifd. Assim, propriedades
de inicialização também são verificadas. O teste real confirmou saída com
erro explícito para `-global migration.x-colo=on` e `migration.x-multifd=on`.
No QMP, uma tentativa conjunta de ativar xbzrle e x-colo foi recusada sem
alterar capacidades. Desativar x-colo foi aceito; consultas e ações posteriores
confirmaram estado NONE, em campanha de **35 respostas**.

O fixture completo passou em **197 verificações**, incluindo modo/failover
inativos, recusas de ações/replicação e chamadas diretas do validador comum
para COLO e multifd. As campanhas separadas de 151/167/185 verificações de
estado/RAM/postcopy também passaram na mesma DLL.

O inventário registrou **715 objetos, 714 fontes e 719 inclusões**: saíram os
dois fontes COLO e o objeto gerado `qapi-events-migration.c`, que deixou de
ter consumidores, e entrou a unidade própria. Somente `migration/options.c`
mudou entre os demais fontes. Sem inputs mais novos ou depfiles extras ausentes.
São **76 outputs, 59 compilados, e 45 entradas de exclusão** na composição.
Passaram **56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas, I/O threads/IOCP, controles anteriores
e **21 testes** do motor.

Evidências em `engine/integration/qemu-static/results/2026-12-18-no-colo{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-no-colo-*.json`.
O verificador cruza contratos/objeto/DLL, exclusões, recusa atômica QMP e
recusas na inicialização com o aceite runtime atual.
Infraestrutura de replicação em bloco/rede, VMState/stream, cabeçalho central
de migração, memória antiga e outras dependências ainda permanecem.
Não há conclusão da etapa 4, mudança de tempo virtual, medida de 3,00× ou
promoção de binários.

### Etapa 4: exclusão da replicação de bloco e proxy COLO de rede [C, M]

Foram retirados `block/replication.c`, `replication.c`, `net/colo.c`,
`net/colo-compare.c` e `net/filter-rewriter.c`. O compositor também elimina
a alternativa `net/colo-stubs.c` das listas desse perfil. O cleanup chamado
pela rede agora usa uma fronteira própria sem estado no módulo no-colo,
com `net/colo-compare.h` independente GPL-3.0-or-later em dois objetos.
Não há driver de replicação, comparador/parser COLO ou classe filter-rewriter
registrados. Filtros gerais filter-buffer/filter-mirror e os backends normais
de arquivo/rede permanecem; isto não é exclusão completa da rede.

O fixture completo passou em **203 verificações**, incluindo ausência das
duas classes COLO/proxy e do driver de replicação, presença dos dois filtros
gerais e cleanup repetido. Os contratos separados de estado/RAM/postcopy/COLO
também foram repetidos na mesma DLL.

O teste real de arquivo tenta criar um driver replication sobre o nó source
já aberto. A chamada foi recusada como driver desconhecido; a lista de nós
antes/depois permaneceu igual, sem nó parcial. Depois da recusa, a cópia de
**256 KiB** por blockdev-backup passou e origem/destino foram conferidos
byte a byte, nos modos **threads** e **native/IOCP**. O schema QAPI ainda
contém tipos de configuração de replicação; isso não registra o driver.

O inventário confirmou a saída dos cinco fontes, nenhuma entrada de fonte
novo e alteração somente de `migration/lqemu-no-colo.c` entre os restantes.
`include/block/replication.h` saiu das inclusões. São **710 objetos, 709 fontes
e 718 inclusões**, sem inputs mais novos ou depfiles extras ausentes.
A composição contém **79 outputs, 60 compilados, e 51 entradas de exclusão**.
Passaram **56/56 comparações de firmware**, seis recargas com **109 verificações**,
seis casos GDB, autoteste de duas placas, controles anteriores e **21 testes**
do motor. O verificador cruza contratos, driver recusado, nós preservados,
I/O normal, inventário, recomposição e hashes dos binários.

Evidências em `engine/integration/qemu-static/results/2026-12-18-no-replication{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-no-replication-*.json`.
Persistem VMState/stream, cabeçalho central de migração, memória antiga e
outras dependências. O passo não conclui a etapa 4, não altera tempo virtual
nem mede 3,00×. A integração completa ao Core e o aceite das demais etapas
continuam pendentes; sem promoção de binários.

### Etapa 4: cabeçalho central de migração próprio e layout reduzido [C, M]

`migration/migration.h`, antes GPL-2.0, foi substituído pelo modelo privado
independente `include/migration/migration.h` do projeto, GPL-3.0-or-later.
O estado outgoing agrupa parâmetros QOM/capacidades e os campos ainda usados
pelos consumidores retidos, sem a antiga estrutura de workers e return path.
Incoming começa pelo estado/status e mantém somente os membros necessários
à compilação do stream VMState retido e às fronteiras inativas.

O layout privado mudou e exige recompilar todos os consumidores; não admite
mistura com objetos compilados usando o cabeçalho anterior. O inventário
confirmou o novo cabeçalho em **11 objetos** recompilados. Foi acrescentada
uma declaração local de worker em no-postcopy para evitar depender do antigo
encadeamento de includes. As inclusões de runstate/announce continuam para
os consumidores legados; não é a remoção integral do stream VMState.

Os membros de sincronização incoming permanecem inertes e não inicializados:
o perfil recusa ativação de migração/postcopy. O marcador PostcopyTmpPage é
somente um placeholder de compilação dos caminhos recusados, não um buffer
de páginas nem um formato de migração compatível. Não foram implementados
workers ou migração ativa nessa substituição.

O mesmo fixture de **203 verificações** foi executado antes e depois, com
hash idêntico do fonte de teste. A referência usou o cabeçalho upstream,
conferido pelo hash e pela DLL preservada. No build Windows medido:

| Medida privada | Antes | Depois |
|---|---:|---:|
| sizeof(MigrationState) | 888 bytes | 552 bytes |
| sizeof(MigrationIncomingState) | 504 bytes | 328 bytes |
| offset de parameters em outgoing | 296 bytes | 168 bytes |
| offset de state em incoming | 344 bytes | 0 bytes |

São tamanhos/offsets das estruturas neste build; não um benchmark de memória
residente ou velocidade. O verificador também comparou todos os parâmetros
padrão expostos por QMP com a referência: permaneceram idênticos.

Continuam **710 objetos, 709 fontes e 718 inclusões**, sem inputs mais novos
ou depfiles extras ausentes. A composição contém **80 outputs, 61 compilados,
e 51 entradas de exclusão**. Passaram **56/56 comparações de firmware**, seis
recargas com **109 verificações**, seis casos GDB, autoteste de duas placas,
I/O threads/IOCP, controles anteriores e **21 testes** do motor. Os contratos
separados de estado/RAM/postcopy/COLO também passaram na DLL nova.

Evidências em `engine/integration/qemu-static/results/2026-12-18-migration-header{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-migration-header-*.json`.
O aceite cruza os dois layouts, parâmetros preservados, fonte do fixture,
DLL de referência, cabeçalho/objetos atuais e a nova evidência runtime.
VMState/stream, memória antiga e outras dependências continuam pendentes,
assim como integração completa ao Core e aceite de todos os fatores até
3,00×. Nenhum binário foi promovido.

### Etapas 4/8: construtor próprio da vista física de memória [C, M]

O renderizador recursivo de regiões em `system/memory.c` foi removido e
substituído por `memory-topology.inc`, independente GPL-3.0-or-later. A
implementação percorre a hierarquia com pilha explícita, reúne candidatos
na ordem de prioridade e resolve as fronteiras de intervalos. Aliases usam
origens assinadas de 128 bits; clipping e atributos readonly/nonvolatile/
unmergeable seguem os caminhos da hierarquia. Um candidato vencedor não é
fragmentado artificialmente por limites de regiões de prioridade inferior.

O construtor é chamado na geração real de FlatViews que alimentam o despacho
físico/TCG do perfil. Não consulta relógios nem executa callbacks de I/O para
construir o mapa. **É uma substituição parcial:** estruturas MemoryRegion,
alocação/refs/simplificação das FlatViews, listeners, transações e o restante
de memory.c continuam antigos. A cláusula histórica desse fonte foi mantida;
esta rodada não aprova sua licença integral nem remove o cabeçalho de memória.

O fixture `memory-topology-test.c` passou em **140.169 verificações e 75
snapshots** com a implementação própria e com `memory.c` upstream recompilado
em seu lugar. O frontend compilado e todos os objetos fora da memória eram
idênticos; os dois mapas produziram digest **fd187beeaf315e22**. Além de
comparar ranges canônicos, o teste verifica independentemente região, offset,
atributos e leituras reais de MMIO. Cobre sobreposições/prioridade, fallback,
clipping, atributos herdados, regiões unmergeable, 64 lotes determinísticos
de mudanças, enable/disable, mudança de endereço/alias offset, mapa vazio,
domínio de 2^64 bytes, alias com origem negativa, aliases encadeados e mudança
ROMD entre backing ROM e callbacks. Não é aceite de todos os recursos de
memória/IOMMU nem um benchmark de ganho de velocidade.

O inventário confirmou alteração somente de `system/memory.c` entre os
fontes e entrada da unidade própria como inclusão em um objeto: **710 objetos,
709 fontes e 719 inclusões**, sem inputs mais novos ou depfiles extras ausentes.
São **82 outputs, 63 compilados, e 51 entradas de exclusão** na composição.
Passaram **56/56 comparações de firmware** contra a DLL anterior real, seis
recargas com **109 verificações**, seis casos GDB, autoteste de duas placas,
I/O threads/IOCP, controles anteriores, contratos de migração e **21 testes**
do motor. A recarga continua cobrindo código automodificável em RAM.

Evidências em `engine/integration/qemu-static/results/2026-12-18-memory-topology{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-memory-topology-*.json`.
O verificador exige seleção do construtor novo, ausência do renderizador
antigo, unidade compilada, mesma fixture/objetos externos à memória, digest
igual e fonte upstream da referência. Também mantém explícito que o código
de memória restante não foi aprovado. VMState/stream, framework/cabeçalhos
de memória e demais etapas permanecem pendentes. O fator 1,00×–3,00× continua
externo ao tempo virtual; este passo não comprova taxa efetiva nem promove binários.

### Etapas 4/8: armazenamento, referências e consolidação próprios das vistas [C, M]

As funções antigas de criação, armazenamento de ranges, referência/liberação
e simplificação das FlatViews saíram de `system/memory.c`. A unidade própria
GPL-3.0-or-later `memory-view.inc` fornece armazenamento por append com
crescimento de capacidade, retenção atômica por CAS sem adquirir contagem
zero, liberação final diferida pela infraestrutura RCU existente e consolidação
em uma passagem. Ranges adjacentes só são unidos com mesma região, offsets
contínuos e atributos/dirty mask compatíveis; cada range absorvido libera sua
referência. O construtor próprio passou a usar esse armazenamento.

O fixture foi ampliado para manter uma vista antiga após publicação de outra:
suas regiões/offsets permaneceram iguais e sua tradução ainda encontrou o
dispositivo anterior. Depois, **quatro leitores concorrentes** adquiriram,
validaram e liberaram vistas enquanto a thread principal executava **128
atualizações**. Cada leitor fez pelo menos 256 ciclos; todos verificaram
ordem, limites e offsets dos ranges sem falhas. Os leitores foram unidos e
desregistrados do RCU antes do encerramento. Isso não conclui unload nem
prova a ausência de todos os leaks do módulo.

Referência upstream e candidata passaram nas mesmas **141.397 verificações
e 76 snapshots**, com digest **b1138635a3d32dad**, frontend compilado e objetos
externos à memória idênticos. O número de iterações concorrentes varia com o
escalonamento do host e não é benchmark de desempenho. O fixture agora usa
os includes/flags do TU de memória, pois os contratos usam a interface privada
de retenção. Os casos anteriores de aliases, clipping, atributos, 2^64 e ROMD
continuam incluídos.

O inventário confirmou alteração somente de `system/memory.c` entre os fontes,
mudança do append na unidade própria de topologia e entrada de memory-view
como inclusão em um objeto: **710 objetos, 709 fontes e 720 inclusões**, sem
inputs mais novos ou depfiles extras ausentes. São **83 outputs, 64 compilados,
e 51 entradas de exclusão**. Passaram **56/56 comparações de firmware**, seis
recargas com **109 verificações**, seis casos GDB, autoteste de duas placas,
I/O threads/IOCP, controles anteriores, contratos de migração e **21 testes**
do motor.

Evidências em `engine/integration/qemu-static/results/2026-12-18-memory-view{,-runtime}.json`,
com dados brutos `engine/benchmarks/results/2026-12-18-memory-view-*.json`.
O verificador cruza seleção das operações próprias, unidade compilada,
contratos comparados e cobertura concorrente. MemoryRegion/estruturas,
listeners, transações, demais acessos e o restante de memory.c continuam
antigos, com seu aviso histórico preservado e sem aprovação integral.
As demais etapas, integração completa ao Core e aceite de todos os fatores
até 3,00× permanecem pendentes. Não houve promoção de binários.

### Etapas 4/8: busca própria de intervalos nas vistas [C, M]

`memory-lookup.inc` substitui o comparador e a busca por bsearch antigos de
`system/memory.c`. A busca própria encontra diretamente o primeiro intervalo
cujo fim ultrapassa a origem da consulta e verifica sua interseção. Usa
extremos Int128 para preservar limites de 2^64, sem callbacks de dispositivos
nem consulta ao relógio. Consultas de tamanho zero preservam a semântica
anterior: encontram um ponto estritamente interior a um range, com tamanho
de resultado zero; em uma fronteira ou lacuna não encontram região.

O fixture acrescenta um oráculo linear independente sobre os ranges
publicados, para sete tamanhos de consulta e vinte origens, em cada snapshot
do mapa pequeno. Confere região, tamanho e os dois offsets, incluindo consultas
que atravessam vários ranges, lacunas, fronteiras e UINT64_MAX. Upstream e
candidata passaram nas mesmas **171.579 verificações/76 snapshots**, com digest
**b1138635a3d32dad** e frontend/objetos externos à memória idênticos. A cobertura
anterior de retenção e quatro leitores concorrentes continua passando.

O inventário contém **710 objetos, 709 fontes e 721 inclusões**; a composição
tem **84 outputs, 65 compilados e 51 entradas de exclusão**. A seleção da busca
própria e a ausência da busca antiga são verificadas por
`verify_mcu_profile.py --lookup-contracts`, junto aos contratos comparados de
topologia e vistas. Dados brutos: `engine/benchmarks/results/2026-12-18-memory-lookup-*.json`.
O restante de memory.c conserva seu aviso histórico; este passo não conclui
MemoryRegion/listeners/transações, integração ao Core ou desempenho a 3,00×.

Aceite desta rodada: **56/56 comparações de firmware**, seis recargas com
**109 verificações**, seis casos GDB, controles básicos e **21/21 testes** do
motor passaram. Resultado composto em
`engine/integration/qemu-static/results/2026-12-18-memory-lookup.json`, com
identidades dos binários e aceite de runtime no arquivo `-runtime.json`.
Os controles opcionais ampliados de migração da rodada anterior não foram
reexecutados nesta rodada; seus relatórios anteriores não são evidência para
o hash atual da DLL. Não houve promoção de binários.

### Etapas 4/8: geração, cache e publicação próprios das vistas [C, M]

`memory-publication.inc` substitui a seleção da raiz compartilhável, geração
do mapa/dispatcher, cache global, reconstrução do cache e publicação RCU antes
implementados diretamente em `system/memory.c`. A construção usa o renderizador,
armazenamento e consolidação próprios das rodadas anteriores. O dispatcher
físico ainda é o existente. Espaços com a mesma raiz canônica compartilham
uma vista; a vista vazia tem uma referência permanente, separada das referências
do cache e dos espaços. Na reconstrução, o cache novo fica pronto antes de
liberar as referências do anterior; os mapas publicados continuam retidos.

A publicação conserva a ordem das duas passagens de listeners e só troca
atomicamente o mapa atual após as notificações de regiões. As referências do
mapa anterior e de sua proteção temporária são liberadas depois da troca.
O protocolo RCU e a infraestrutura de listeners continuam sendo os existentes.
Não há mudança de relógio ou callbacks de I/O na geração dos mapas.

O fixture acrescenta dois espaços com raiz/alias equivalentes e dois listeners.
Confere compartilhamento de vistas, transação aninhada sem publicação precoce,
uma notificação begin/commit por lote, exclusão antes da publicação, lote vazio
sem notificações, retorno da região, e tradução da vista retida após duas
publicações. A candidata e o upstream passaram nas mesmas **171.609
verificações/76 snapshots**, com digest **b1138635a3d32dad**, mesmo frontend
compilado e mesmos objetos externos à memória. Continuam os quatro leitores
concorrentes e as 128 atualizações dos testes anteriores.

Composição atual: **85 outputs, 66 compilados e 51 entradas de exclusão**.
Inventário: **710 objetos, 709 fontes e 722 inclusões**. A seleção da unidade
própria e a ausência dos antigos geradores/cache/publicador são verificadas
por `verify_mcu_profile.py --publication-contracts`, junto às comparações de
topologia/vistas/busca. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-publication-*.json`.
MemoryRegion, listeners, transações, acesso e partes restantes de memory.c
continuam antigos e com aviso histórico preservado. A integração completa
ao Core e o aceite de velocidade de 1,00× a 3,00× continuam pendentes.

Aceite desta rodada em
`engine/integration/qemu-static/results/2026-12-18-memory-publication{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste com duas placas e **21/21 testes** do motor passaram. Os controles
ampliados de QOM/display/MCU, dirty bitmap/multifd/RAM/COLO, I/O threads/IOCP e
contratos de migração/replicação/cabeçalho foram reexecutados e conferidos para
os hashes atuais. O inventário não apresentou inputs mais novos que os objetos
nem depfiles extras ausentes; somente memory.c mudou entre os fontes em relação
à rodada de busca. O autoteste de duas placas é funcional, não um benchmark de
velocidade. Não houve promoção de binários nem aprovação integral do módulo.

### Etapas 4/8: diferenças de mapas e transações próprias [C, M]

`memory-updates.inc` substitui a comparação de FlatRanges, as passagens de
atualização de topologia e begin/commit de transações antes implementados em
`system/memory.c`. A nova diferença percorre um mapa por passagem, com cursor
monotônico no outro: remove primeiro os mapeamentos alterados e depois processa
adições, trechos preservados e transições de dirty logging. Cada passagem é
linear no número de ranges. A igualdade de mapeamento inclui região, endereço,
tamanho, offset e atributos; dirty mask é tratada separadamente.

Transações aninhadas só publicam na saída do último nível. O lote de topologia
reconstrói o cache, notifica begin, publica os espaços/atualiza eventfds e
notifica commit. Um lote só de eventfds atualiza o transporte sem substituir
o mapa nem emitir begin/commit. O código mantém o flush de MMIO coalescido ao
entrar e verifica a profundidade/BQL ao sair. As filas de listeners, macros de
notificação, infraestrutura de eventfds e dispatcher físico continuam existentes.

O fixture acrescenta dois listeners de prioridades distintas no mesmo espaço.
Confere sequências explícitas de begin/commit, remoção em prioridade reversa,
adição/nop em prioridade direta, log_start direto e log_stop reverso, com
máscaras antigas/novas corretas e mapa antigo ainda publicado nos callbacks.
Também cobre mudança conjunta de endereço/tamanho, inserção de outro range,
movimento que cruza esse range preservado, exclusão parcial do mapa e dois
lotes só de eventfd sem mudança de identidade do mapa. Candidata e upstream
passaram nas mesmas **171.748 verificações/76 snapshots**, com digest
**b1138635a3d32dad**, frontend e objetos externos à memória idênticos.

Composição atual: **86 outputs, 67 compilados e 51 entradas de exclusão**.
Inventário: **710 objetos, 709 fontes e 723 inclusões**. O verificador composto
aceita `--update-contracts` junto aos contratos comparados de publicação,
topologia, vistas e busca, exigindo a unidade compilada e ausência das funções
antigas. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-updates-*.json`.
Ainda faltam MemoryRegion, demais listeners/acessos/cabeçalhos e outras partes
de memory.c, cujo aviso histórico permanece. Integração completa ao Core,
desligamento completo e aceite de 1,00× a 3,00× seguem pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-updates{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados de QMP/QOM/display/MCU,
I/O threads/IOCP, contratos de migração/replicação/cabeçalho e **21/21 testes**
do motor passaram. O inventário confirmou somente memory.c alterado entre
fontes, atualização da chamada na unidade de publicação e a nova inclusão de
updates; não há inputs mais novos que objetos nem depfiles extras ausentes.
O autoteste de duas placas não comprova velocidade efetiva. Não houve promoção
de binários nem aprovação integral do módulo.

### Etapas 4/8: registro, replay e remoção próprios de listeners [C, M]

`memory-listeners.inc` substitui a associação de listeners aos espaços de
endereços e as notificações iniciais/finais antes implementadas em
`system/memory.c`. A inserção percorre as filas a partir do fim e mantém ordem
de registro para prioridades iguais. O replay retém uma vista durante todas
as notificações: entrada envia região, MMIO coalescido e logging; saída envia
logging, MMIO coalescido e região. Ambas incluem os eventfds existentes e
begin/commit. A contagem de interessados em eventfds acompanha a associação.
Remoção repetida é inócua e a remoção em lote esvazia a fila do espaço.

O fixture registra três listeners em prioridades 20, 10 e 10 sobre um mapa
com logging/MMIO coalescido configurados. Após o primeiro registro, instala
um eventfd para conferir o replay completo nos dois registros posteriores.
Valida sequências explícitas, endereço/tamanho coalescidos, ordem estável de
prioridades iguais, remoção/re-registro, nova ordem entre prioridades iguais,
notificação global de mudança de logging, remoção repetida e em lote, filas
vazias, ponteiros de associação limpos e contagem de eventfds zerada.
Candidata e upstream passaram nas mesmas **171.899 verificações/76 snapshots**,
com digest **b1138635a3d32dad**, frontend e objetos externos à memória idênticos.
O caminho de entrada durante logging global já ativo não foi exercitado por
esses casos; não se trata de aceite de todos os recursos de listeners.

Composição atual: **87 outputs, 68 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 724 inclusões**. Use
`verify_mcu_profile.py --listener-contracts` junto aos contratos comparados
anteriores. O verificador exige seleção da unidade compilada, ausência das
funções antigas de associação e a cobertura comparada de replay/remoção.
Dados brutos em `engine/benchmarks/results/2026-12-18-memory-listeners-*.json`.
As filas/macros de listeners, funções globais de dirty tracking, despacho
coalescido/eventfds, MemoryRegion e demais partes de memory.c/cabeçalhos
continuam existentes. O aviso histórico permanece; integração completa ao
Core, desligamento completo e aceite até 3,00× continuam pendentes.

Aceite desta rodada em
`engine/integration/qemu-static/results/2026-12-18-memory-listeners{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou apenas memory.c alterado entre fontes e a nova inclusão de listeners,
sem inputs mais novos que objetos nem depfiles extras ausentes. O autoteste
de duas placas é funcional e não comprova velocidade efetiva. Não houve
promoção de binários nem aprovação integral da biblioteca.

### Etapas 4/8: consultas e handles próprios das vistas [C, M]

`memory-query.inc` substitui a aquisição pública de vistas sob RCU, enumeração
de ranges, consultas relativas de regiões, teste de presença e cópia/liberação
de MemoryRegionSection antes implementados em `system/memory.c`. A consulta
acumula offsets dos containers, encontra o espaço da raiz e usa a busca própria
do primeiro range sobreposto; calcula limites e offsets com Int128. A enumeração
para imediatamente quando o callback retorna true. A aquisição tenta reter
atomicamente o mapa corrente e repete sob RCU se a referência já chegou a zero.

Uma consulta retorna a referência da região, mantendo a vista como handle
emprestado conforme o contrato existente. A cópia de uma seção adquire suas
próprias referências da vista e da região. O fixture retém explicitamente a
vista durante a cópia; após soltar a referência explícita e desativar a região,
a cópia ainda traduz o mapa antigo com os offsets/atributos anteriores. Isso
não permite copiar handles já expirados nem conclui o lifetime de todo o QOM.

Os casos novos conferem origem na folha e no container, clipping da consulta,
readonly/nonvolatile herdados, quatro formatos de cópia (completa, só vista,
só região e vazia), incrementos/decrementos de referência da vista, presença
em folha/container/raiz e ausência em lacuna/raiz sem espaço, enumeração completa,
parada no primeiro range e mapa vazio. Candidata e upstream passaram nas mesmas
**171.926 verificações/76 snapshots**, com digest **b1138635a3d32dad**, frontend
compilado e objetos externos à memória idênticos. Os quatro leitores concorrentes
e as 128 atualizações anteriores agora passam pela aquisição/enumeração próprias.

Composição atual: **88 outputs, 69 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 725 inclusões**. Use
`verify_mcu_profile.py --query-contracts` junto aos contratos comparados
anteriores. O verificador confere a unidade compilada, a seleção da busca pela
consulta própria e a ausência das funções antigas. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-query-*.json`.
MemoryRegion, RCU/QOM, dirty tracking, eventfds/coalescido e partes restantes de
memory.c/cabeçalhos continuam existentes, com o aviso histórico preservado.
Integração completa ao Core, desligamento completo e aceite até 3,00× pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-query{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. Inventário
sem inputs mais novos que objetos ou depfiles extras ausentes, com apenas
memory.c alterado entre fontes e a nova inclusão de query. O autoteste de duas
placas é funcional e não comprova taxa efetiva. Não houve promoção de binários
nem aprovação integral da biblioteca.

### Etapas 4/8: registros e projeção próprios de eventfds de memória [C, M]

`memory-eventfd-key.inc` e `memory-eventfds.inc` substituem comparação/matching,
armazenamento de registros, projeção por FlatView e diferenças notificadas aos
listeners antes implementados em `system/memory.c`. A inserção usa busca binária
estável, a projeção usa um array dinâmico e o merge notifica adições em prioridade
reversa e remoções em prioridade direta. A exclusão remove o primeiro matching,
preservando o registro de tamanho zero como wildcard de largura. O armazenamento
da região não é reduzido em cada exclusão; continua liberado pelo finalize
existente. A ordem da projeção e a extensão original dos registros são mantidas.

A escrita MMIO existente agora usa o matching próprio; seu restante continua
antigo. As transações de topologia e as que alteram apenas eventfds usam o novo
refresh. Não há consulta de relógio nem avanço do tempo virtual nessa camada.
Os EventNotifiers do hospedeiro continuam sendo os existentes, sem substituição
das primitivas de sistema operacional nesta rodada.

O fixture registra dois listeners e verifica todas as notificações esperadas
(prioridade, endereço, tamanho, match/data e identidade do notifier). Cobre
projeção de uma folha em seu endereço e por alias parcial, registros com e sem
filtro de valor, tamanho zero, duplicata com remoção de uma ocorrência, ausência
de troca do mapa em lotes só de eventfd, dispositivo big-endian e conversão de
dados, desativação/reativação e esvaziamento. Escritas MMIO reais sinalizam quatro
vezes os notificadores esperados, enquanto um valor diferente não sinaliza.
Candidata e upstream passaram nas mesmas **172.193 verificações/76 snapshots**,
com digest **b1138635a3d32dad**, frontend e objetos externos à memória idênticos.

Composição atual: **90 outputs, 71 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 727 inclusões**. Use
`verify_mcu_profile.py --eventfd-contracts` junto aos contratos comparados
anteriores. O verificador exige as duas unidades compiladas, ausência das
funções antigas, matching selecionado na escrita e refresh nas duas formas de
transação. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-eventfds-*.json`.
MemoryRegion, dispatcher de acessos, coalescido, dirty tracking, RCU/QOM e
restante de memory.c/cabeçalhos continuam existentes com aviso histórico.
Integração completa ao Core, desligamento completo e aceite até 3,00× pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-eventfds{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
não encontrou inputs mais novos que os objetos nem depfiles extras ausentes;
apenas memory.c mudou entre fontes, com a chamada de refresh atualizada na
unidade própria de transações e duas inclusões novas. O autoteste de duas placas
é funcional e não comprova taxa efetiva. Não houve promoção de binários nem
aprovação integral da biblioteca.

### Etapas 4/8: registros e clipping próprios de MMIO coalescido [C, M]

`memory-coalesced.inc` substitui registro/remoção, projeção com clipping,
notificações aos listeners e controle das flags de flush antes implementados em
`system/memory.c`. A projeção usa extremos Int128 para intersectar o intervalo
registrado com cada range publicado, inclusive aliases parciais. A atualização
de mapas e o replay de listeners usam a nova unidade. A operação de flush em si
continua delegada ao buffer existente; esta rodada não testa drenagem de um
buffer de acelerador nem substitui primitivas de host/relógio.

**Correção de comportamento demonstrada:** no upstream fixado, o replay de
um listener encerra a lista de intervalos de uma região no primeiro intervalo
sem interseção. Em alias parcial, isso omite intervalos posteriores válidos.
A unidade própria continua percorrendo a lista e notifica todos os intervalos
que têm interseção. O fixture configura um intervalo fora do alias seguido de
outro parcialmente dentro: candidata recebe três notificações iniciais
(duas diretas e uma no alias); upstream recebe só as duas diretas. Na remoção,
após um terceiro registro, candidata recebe cinco e upstream só três.

O teste do upstream usa um modo **explícito de expectativa da omissão**, ativado
somente por `--reference`; valida exatamente esse contraexemplo antigo, não a
semântica corrigida. Os relatórios distinguem `coalescedReplayComplete: true`
na candidata e `false` na referência, e stdout `replay=complete`/`legacy-gap`.
Isso não é uma declaração de equivalência total dos callbacks. Ambos executam
**172.206 verificações/76 snapshots** e os mapas mantêm digest
**b1138635a3d32dad**, com frontend e objetos externos à memória idênticos.

Os casos adicionais conferem clipping do alias, inclusão de registro com
listener já ativo (sem a omissão nos dois casos), remoção de todos os registros,
replay de coalescing da região inteira e flags de flush com lista vazia/não vazia.
As coberturas anteriores de memória, concorrência, aliases, logging e eventfds
continuam incluídas. Não se trata de aceite integral de coalescing de aceleradores.

Composição atual: **91 outputs, 72 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 728 inclusões**. Use
`verify_mcu_profile.py --coalesced-contracts` junto aos contratos comparados
anteriores; o gate exige a unidade compilada, ausência das funções antigas e
evidência explícita da omissão/correção. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-coalesced-*.json`.
MemoryRegion, dispatcher, dirty tracking, RCU/QOM e demais partes de
memory.c/cabeçalhos continuam existentes com aviso histórico. Integração
completa ao Core, desligamento completo e aceite até 3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-coalesced{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O gate
composto exige `coalescedReplayGapCorrected: true` com a referência específica
da omissão; os resultados não afirmam equivalência desse replay. Inventário
sem inputs mais novos que objetos nem depfiles extras ausentes, somente memory.c
alterado entre fontes, atualizações das chamadas em listeners/updates e a nova
inclusão de coalesced. O autoteste de duas placas não comprova taxa efetiva.
Não houve promoção de binários nem aprovação integral da biblioteca.

### Etapas 4/8: alterações próprias da hierarquia de regiões [C, M]

`memory-graph.inc` substitui inclusão/remoção de sub-regiões, ordenação por
prioridade e setters de enable, tamanho, endereço, offset de alias e unmergeable
antes implementados em `system/memory.c`. Prioridade maior vence; entre iguais,
o registro mais recente fica primeiro. Mover uma região no mesmo container
reposiciona seu link mantendo a referência de associação e as contagens dos
alvos de aliases. A remoção captura a necessidade de atualizar o mapa antes
de liberar a referência da região. As mudanças passam pelas transações próprias.

O fixture verifica sobreposição com prioridades iguais/diferentes, movimento
que muda o desempate, desativação do vencedor e fallback, remoção/reinclusão
com prioridade padrão, alias de dois níveis, contagens mapped_via_alias e
consultas de offsets antes/depois de movimento e mudança de alias offset.
Também confere setters sem mudança preservando a identidade da vista, movimento
de região solta, tamanhos zero e 2^64 e alterações sob container desativado.

O fixture completo passou em **172.246 verificações/76 snapshots** na candidata
e referência upstream, com digest de mapas **b1138635a3d32dad**, frontend
compilado e objetos externos à memória idênticos. Os casos novos de hierarquia
têm o mesmo resultado. A expectativa explícita da omissão antiga de replay
coalescido permanece apenas na referência, conforme a rodada anterior; não é
uma declaração de equivalência total desses callbacks.

Composição atual: **92 outputs, 73 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 729 inclusões**. Use
`verify_mcu_profile.py --graph-contracts` junto aos contratos comparados
anteriores. O gate exige a unidade compilada, ausência dos mutadores antigos e
cobertura de prioridades, aliases, movimento e tamanhos. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-graph-*.json`.
As estruturas MemoryRegion, inicialização/finalização, demais atributos/acessos,
dirty tracking, RCU/QOM e partes restantes de memory.c/cabeçalhos permanecem
existentes com aviso histórico. Integração completa ao Core, desligamento completo
e aceite até 3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-graph{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes e a nova inclusão de graph,
sem inputs mais novos que objetos nem depfiles extras ausentes. O autoteste de
duas placas é funcional e não comprova taxa efetiva. Não houve promoção de
binários nem aprovação integral da biblioteca.

### Etapas 4/8: referências, finalização e atributos próprios de regiões [C, M]

`memory-region-state.inc` substitui retenção/liberação do dono, finalização,
consultas básicas de metadata e setters de readonly/nonvolatile/ROMD antes
implementados em `system/memory.c`. Referências de uma região com owner retêm
o objeto que contém seu estado de callbacks; regiões sem owner mantêm o contrato
existente de lifetime permanente. O getter público de owner continua retornando
o parent QOM, distinguindo-o do campo usado para retenção. A finalização desativa
a região diretamente, remove filhos em transação, chama o destrutor e libera
registros coalescidos, eventfds e nome. O QOM e o destrutor de RAM existentes
continuam responsáveis pelos seus respectivos recursos.

O fixture cria dois objetos QOM reais com regiões embutidas e contadores de
destrutor/finalização. No primeiro caso, uma cópia contendo só a região mantém
o dono vivo depois de soltar a referência externa; liberar a cópia finaliza
exatamente uma vez. No segundo, a cópia completa de uma seção mantém o dono vivo
após a retirada da região do mapa e drenagem do RCU. A vista antiga ainda traduz
o offset correto; após liberar a cópia e drenar novamente, ambos os contadores
chegam exatamente a dois. O teste cobre refs nulas/ownerless, getters de região
MMIO, atributos herdados no handle e setters sem mudança preservando a vista.
Não é prova de todo lifetime QOM, destruição de RAM ou unload completo.

Fixture completo: **172.263 verificações/76 snapshots** em candidata e upstream,
digest de mapas **b1138635a3d32dad**, frontend compilado e objetos externos à memória
idênticos. Os casos novos têm o mesmo resultado; permanece explícita a diferença
anterior de replay coalescido corrigida na candidata, conforme documentação da
rodada correspondente.

Composição atual: **93 outputs, 74 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 730 inclusões**. Use
`verify_mcu_profile.py --region-state-contracts` junto aos contratos comparados
anteriores. O gate exige a unidade compilada, seleção do finalizador e ausência
das funções antigas, além dos dois donos finalizados nos contratos. Dados brutos:
`engine/benchmarks/results/2026-12-18-memory-region-state-*.json`.
Estruturas/inicialização, demais acessos, dirty tracking, RCU/QOM e partes de
memory.c/cabeçalhos continuam existentes com aviso histórico. Integração completa
ao Core, desligamento completo e aceite até 3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-region-state{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. Inventário
sem inputs mais novos que objetos nem depfiles extras ausentes, somente memory.c
alterado entre fontes e a nova inclusão de region-state. A seleção do finalizador
é conferida sem depender do espaçamento da atribuição no TypeInfo. O autoteste
de duas placas não comprova taxa efetiva. Não houve promoção de binários nem
aprovação integral da biblioteca.

### Etapas 4/8: construção e propriedades próprias de regiões [C, M]

`memory-region-init.inc` substitui a inicialização comum de regiões e bootstrap
do tipo MemoryRegion, escape de nomes e propriedades QOM antes implementados em
`system/memory.c`. Nomes reservados usam escapes hexadecimais antes da propriedade
indexada; o nome descritivo original é preservado. O owner explícito recebe o
filho QOM; nomes sem owner usam o container unattached existente. Sem nome, não
há associação automática. Os getters de container, addr, prioridade e tamanho
mantêm a interface existente e propriedades sem setter permanecem de leitura.
O wrapper de destruição de RAM continua chamando o RAMBlock existente; não é
substituição da alocação de RAM. O initializer específico de IOMMU permanece
existente, sem renomeação ou substituição nesta rodada.

O fixture usa um tipo QOM concreto de teste e valida nomes com `/`, colchetes
e barra invertida, duplicatas numeradas, nome vazio e UTF-8, região sem nome
recebendo nome pelo parent QOM, defaults de flags/filas/destrutor, tamanho 2^64,
container vazio/anexado/removido, addr, prioridade negativa e size. Três
tentativas de escrita nas propriedades de leitura são recusadas sem alterar
estado.

Fixture completo: **172.291 verificações/76 snapshots** na candidata e upstream,
digest de mapas **b1138635a3d32dad**, frontend compilado e objetos externos à
memória idênticos. Os casos novos têm o mesmo resultado; permanece explícita a
diferença anterior de replay coalescido corrigida apenas na candidata.

Composição atual: **94 outputs, 75 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 731 inclusões**. Use
`verify_mcu_profile.py --region-init-contracts` junto aos contratos anteriores.
O gate exige a unidade compilada, seleção do bootstrap, ausência das funções
antigas e preservação do initializer específico de IOMMU. Dados brutos:
`engine/benchmarks/results/2026-12-18-memory-region-init-*.json`.
Construtores específicos RAM/ROM/IO/IOMMU, estruturas/cabeçalhos, despacho,
dirty tracking e partes restantes de memory.c continuam existentes com aviso
histórico. Integração completa ao Core, desligamento completo e aceite até
3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-region-init{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes e a nova inclusão de region-init,
sem inputs mais novos que objetos nem depfiles extras ausentes. O autoteste de
duas placas é funcional e não comprova taxa efetiva. Não houve promoção de
binários nem aprovação integral da biblioteca.

### Etapas 4/8: construtores tipados próprios de regiões [C, M]

`memory-region-builders.inc` substitui os construtores de IO, alias, RAM/ROM
nomigrate, backing externo, RAM device, ROM device e RAM redimensionável, além
da classificação de larguras de IO que podem usar o caminho direto. Os
construtores compartilham inicialização de backing e tratamento do erro retornado
pelo alocador. As flags de RAM device/ops/opaque são configuradas antes de chamar
o alocador, preservando o estado observado por notificadores de RAMBlock.
As chamadas de alocação/liberação de RAMBlock continuam existentes; este passo
não substitui backing, tradução física ou callbacks de RAM device.

O fixture valida dez configurações de larguras de IO (incluindo limites padrão,
restritos, big-endian, callbacks com atributos/accepts, callbacks ausentes e
ops nulas), flags dos construtores e leituras/escritas reais em RAM. Escrita por
alias alcança o backing externo correto; RAM device alcança seu buffer; ROM
recusa escrita e conserva bytes; ROM device alterna leitura do backing/callback
com ROMD. A RAM redimensionável chama o callback uma vez e passa a 0x2000 bytes.
Dois buffers externos continuam válidos após destruir regiões e drenar RCU,
sendo liberados pelo próprio fixture depois da remoção das referências.

Fixture completo: **172.347 verificações/76 snapshots** em candidata e upstream,
digest de mapas **b1138635a3d32dad**, frontend compilado e objetos externos à
memória idênticos. Casos novos equivalentes; permanece explícita a diferença
anterior do replay coalescido. Os corpos condicionais POSIX dos construtores
from_file/from_fd também foram substituídos no fonte, mas não foram compilados
nem exercitados neste build Windows. Falhas de alocação não foram injetadas;
o tratamento de erro tem cobertura de composição/fonte, não aceite de fault
injection. Não há aceite integral de todas as flags/backends de RAM.

Composição atual: **95 outputs, 76 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 732 inclusões**. Use
`verify_mcu_profile.py --region-builders-contracts` junto aos contratos anteriores.
O gate exige a unidade compilada, ausência dos construtores antigos e a cobertura
tipada, mantendo explícito `ramBlockBackendStillExisting: true`. Dados brutos:
`engine/benchmarks/results/2026-12-18-memory-region-builders-*.json`.
IOMMU, wrappers com registro de migração, dispatcher, dirty tracking e partes
restantes de memory.c/cabeçalhos continuam existentes com aviso histórico.
Integração completa ao Core, desligamento completo e aceite até 3,00× pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-region-builders{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes e a nova inclusão de builders,
sem inputs mais novos que objetos nem depfiles extras ausentes. O autoteste de
duas placas é funcional e não comprova taxa efetiva. Não houve promoção de
binários nem aprovação integral da biblioteca.

### Etapas 4/8: ciclo de vida próprio de espaços de endereços [C, M]

`memory-address-space.inc` substitui criação e destruição diferida de AddressSpace
antes implementadas em `system/memory.c`. Inicializa filas, lock, contadores,
nome e limites de bounce buffer e usa a publicação/eventfds próprios. A retirada
da lista global precede a liberação diferida em RCU. O cleanup libera buffers e
nome antes da referência final à raiz, pois o próprio AddressSpace pode estar
embutido no owner da região. Locks, map clients e a infraestrutura RCU continuam
existentes; as precondições de ausência de listeners/clients/bounce buffers no
cleanup são preservadas.

**Correção de retenção demonstrada:** o cache antigo retém a vista/owner de uma
raiz após destruir seu último espaço, até ocorrer outra mudança de topologia.
O código próprio remove a entrada quando nenhum espaço restante usa a mesma
raiz canônica. Vistas compartilhadas e handles explícitos preservam suas próprias
referências. O fixture faz quatro ciclos com dois espaços embutidos no mesmo
owner: fechar o primeiro conserva o mapa do segundo; fechar ambos conserva o
handle retido; soltar o handle e drenar RCU finaliza o owner na candidata.

Na referência upstream, o fixture valida explicitamente que o owner ainda está
retido nesse ponto e força uma mudança de topologia sem relação para liberá-lo.
Os relatórios distinguem `addressSpaceCacheReleased: true`/`false` e stdout
`cache=released`/`legacy-retention`. Isso não é equivalência total do lifetime.
Há ainda um caso de espaço embutido com raiz desativada/mapa vazio, no qual a
referência final à raiz pode liberar o próprio owner do espaço. Nomes/defaults,
limites/filas, compartilhamento, tradução retida e contadores de destruição são
conferidos. Dois drains explícitos cobrem cleanup do espaço e aposentadoria
posterior da vista; não é aceite de unload integral de toda a CPU/dispositivos.

Fixture completo: **172.398 verificações/76 snapshots**, digest de mapas
**b1138635a3d32dad**, frontend compilado e objetos externos à memória idênticos.
As expectativas antigas ficam restritas à referência, incluindo a diferença
anterior do replay coalescido. O verificador exige as duas correções como tais.

Composição atual: **96 outputs, 77 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 733 inclusões**. Use
`verify_mcu_profile.py --address-space-contracts` junto aos contratos anteriores.
O gate exige a unidade compilada, ausência do lifecycle antigo e evidência da
retenção/correção. Dados brutos:
`engine/benchmarks/results/2026-12-18-memory-address-space-*.json`.
Dispatcher, dirty tracking, IOMMU, wrappers, estruturas/cabeçalhos e demais
partes de memory.c continuam existentes com aviso histórico. Integração completa
ao Core, desligamento completo e aceite até 3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-address-space{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram para a versão
final. O gate exige `unusedViewCacheRetentionCorrected: true` e a expectativa
específica da retenção antiga na referência. O inventário confirmou somente
memory.c alterado entre fontes e a nova inclusão de address-space, sem inputs
mais novos que objetos nem depfiles extras ausentes. O autoteste de duas placas
não comprova taxa efetiva. Não houve promoção de binários nem aprovação integral
da biblioteca.

### Etapas 4/8: exclusão dos diagnósticos HMP de árvore de memória [C, M]

O bloco de impressão de árvore de memória saiu de `system/memory.c`, incluindo
formatação de regiões/donos, iteração de espaços/vistas para diagnóstico e a
entrada `mtree_info`. A busca no worktree fixado encontrou somente um consumidor
em C, `monitor/hmp-cmds.c`, já excluído do perfil MCU. Não há stub novo: a ligação
real do objeto, EXE e DLL confirma que o perfil não precisa dessa entrada. O
include direto de qemu-print foi removido desse TU; o cabeçalho continua usado
por outros objetos. O protótipo legado em exec/memory.h e helpers de impressão
em fontes permissivos não foram tratados como exclusão integral desses arquivos.

A DLL aceita da rodada anterior ainda continha o símbolo `mtree_info`. O gate
`verify_mcu_profile.py --no-memory-tree --memory-tree-reference-dll <dll>
--memory-tree-reference <aceite>` exige esse símbolo na referência aceita e sua
ausência no objeto de memória, DLL e EXE atuais. Também exige `memory_region_find`
presente em todas essas tabelas, para não considerar tabela vazia/stripped como
prova de exclusão, e confirma que o consumidor HMP não está no inventário ligado.

O fixture completo foi reexecutado sem alteração: **172.398 verificações/76
snapshots**, digest de mapas **b1138635a3d32dad**, frontend compilado e objetos
externos à memória idênticos entre candidata e referência upstream. Permanecem
explícitas as duas expectativas antigas na referência (replay coalescido e
retenção do cache), corrigidas na candidata. Não se trata de aceite do diagnóstico
removido nem de retorno do terminal HMP; o perfil já o declarava indisponível.

Composição: **96 outputs, 77 compilados e 51 entradas de exclusão de fontes**;
inventário: **710 objetos, 709 fontes e 733 inclusões**. Esta exclusão é de um
bloco dentro de um fonte, portanto não acrescenta uma entrada Meson à contagem.
Dados brutos em `engine/benchmarks/results/2026-12-18-no-memory-tree-*.json`.
Despacho, dirty tracking, IOMMU, wrappers e partes restantes de memory.c/cabeçalhos
continuam existentes com aviso histórico. Integração completa ao Core,
desligamento completo e aceite até 3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-no-memory-tree{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O gate
confirmou mtree_info presente na DLL anterior aceita e ausente no objeto/DLL/EXE
atuais, com memory_region_find presente nas três tabelas atuais. O inventário
confirmou apenas memory.c alterado entre fontes, sem inputs mais novos que
objetos nem depfiles extras ausentes. O autoteste de duas placas não comprova
taxa efetiva. Não houve promoção de binários nem aprovação integral da biblioteca.

### Etapas 4/8: validação de acessos e callbacks próprios de RAM device [C, M]

`memory-access-policy.inc` substitui aceitação de acessos MMIO, fallback
unassigned e callbacks de leitura/escrita de RAM device antes implementados em
`system/memory.c`. A validação chama accepts antes das restrições de alinhamento
e largura, preserva max_access_size zero como compatibilidade e relê a tabela
de operações após accepts, caso o dispositivo a troque durante o callback.
A recusa dessa validação continua produzindo MEMTX_DECODE_ERROR no despacho,
com zero na leitura unassigned.
As mensagens de diagnóstico de tamanho inválido não são tratadas como ABI.

Os callbacks de RAM device usam memcpy de larguras fixas 1/2/4/8 sobre valores
nativos, sem exigir alinhamento do backing, e mantêm os tracepoints existentes.
O construtor próprio passa a selecioná-los. RAMBlock, regras gerais de despacho,
conversão de endianness e ajuste de largura/reentrância fora dessa unidade ainda
são existentes. A validação desta rodada é no host Windows atual, não aceite de
RAM device em todos os hosts ou configurações de endianness.

O fixture confere vinte casos tabelados de alinhamento/limites/callbacks, cada
um em quatro combinações read/write e secure. Verifica endereço, largura,
direção e atributos user/secure/requester/space/pid/unspecified/memory recebidos.
Inclui limites padrão, mínimo ignorado com máximo zero, intervalo inconsistente,
callbacks ausentes, veto antes do alinhamento e ausência de read/write callbacks
quando o acesso é recusado. Um caso adicional troca ops dentro de accepts e
exige os novos limites, preservando o comportamento do upstream. Leitura/escrita
unassigned e RAM device em quatro larguras/oito offsets conferem dados e bytes
vizinhos, inclusive acessos desalinhados.

Fixture final: **172.741 verificações/76 snapshots** em candidata e upstream,
digest de mapas **b1138635a3d32dad**, frontend compilado e objetos externos à
memória idênticos. Casos novos equivalentes; permanecem explícitas as diferenças
anteriores de replay coalescido e retenção de cache corrigidas na candidata.

Composição atual: **97 outputs, 78 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 734 inclusões**. Use
`verify_mcu_profile.py --access-policy-contracts` junto aos contratos anteriores.
O gate exige a unidade compilada, seleção dos callbacks próprios/fallback e
ausência das implementações antigas. Dados brutos:
`engine/benchmarks/results/2026-12-18-memory-access-policy-*.json`.
Despacho restante, dirty tracking, IOMMU, wrappers e partes de memory.c/cabeçalhos
continuam existentes com aviso histórico. Integração completa ao Core,
desligamento completo e aceite até 3,00× continuam pendentes.

Aceite final em `engine/integration/qemu-static/results/2026-12-18-memory-access-policy{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram após o ajuste
de reconfiguração em accepts. O inventário confirmou somente memory.c alterado
entre fontes, seleção dos callbacks na unidade de builders e a nova inclusão
de access-policy, sem inputs mais novos que objetos nem depfiles extras ausentes.
O autoteste de duas placas não comprova taxa efetiva. Não houve promoção de
binários nem aprovação integral da biblioteca.

### Etapas 4/8: engine e entradas próprias de despacho MMIO [C, M]

`memory-access-engine.inc` e `memory-dispatch.inc` substituem conversão de
endianness, composição/extração de valores, divisão por largura de callback,
accessors simples/com atributos, guards de reentrada, abandono de acessos e
entradas públicas de leitura/escrita antes implementados em `system/memory.c`.
A validação própria precede o acesso; aliases conservam a sequência de epochs
por nível e escritas continuam selecionando os eventfds próprios antes dos
callbacks. O caminho de KVM preserva a condição existente de bypass de eventfd,
mas não foi exercitado neste perfil Windows/TCG.

Cada operação captura a largura e o tipo de callback, combina resultados de
erro por OR e conserva os dados produzidos pelos trechos. Endianness do dispositivo
define a composição; a operação solicitada define a conversão final. Mantêm-se
as chamadas de trace, incluindo subpage e endereço absoluto; o contexto de CPU
só é consultado quando o tracepoint correspondente é usado. Não há consulta de
relógio nem avanço de tempo virtual nessa camada. Tracing habilitado e hosts de
endianness diferente não receberam aceite runtime específico nesta rodada.

O fixture acrescenta **128 combinações** de largura solicitada, máximo do
callback, endian de dispositivo/operação e callbacks simples/com atributos.
Verifica ordem/endereço/largura dos trechos, valores e bytes vizinhos, atributos
e OR dos erros, sem interromper os trechos posteriores. Dois casos de widening
preservam inclusive o retorno legado do accessor largo em leitura byte little
endian. Aliases de dois níveis conferem offset acumulado e três epochs.

Dois dispositivos QOM concretos verificam bloqueio de reentrada no mesmo dono,
bypass explícito e readonly, cadeia entre dispositivos com retorno ao primeiro,
limpeza normal dos guards, abandono por longjmp com dois guards ativos, limpeza
idempotente e nova leitura após recuperação. O warning de bloqueio é esperado
no fixture e aparece em candidata/upstream. O estado modificado durante longjmp
é estático, evitando leitura de automáticos indeterminados no teste.

Fixture final: **174.430 verificações/76 snapshots**, digest de mapas
**b1138635a3d32dad**, frontend compilado e objetos externos à memória idênticos
entre candidata e upstream. Mantêm-se explícitas as duas diferenças anteriores
de replay coalescido e retenção de cache corrigidas na candidata.

Composição atual: **99 outputs, 80 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 736 inclusões**. Use
`verify_mcu_profile.py --dispatch-contracts` junto aos contratos anteriores.
O gate exige as duas unidades compiladas, seleção dos callbacks/fallback/eventfd
e ausência do engine/entradas antigos. Dados brutos:
`engine/benchmarks/results/2026-12-18-memory-dispatch-*.json`.
Dirty tracking, IOMMU, wrappers, estruturas/cabeçalhos e demais partes de memory.c
continuam existentes com aviso histórico. Integração completa ao Core,
desligamento completo e aceite até 3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-dispatch{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou apenas memory.c alterado entre fontes, troca das chamadas nas unidades
de policy/eventfds e duas inclusões novas, sem inputs mais novos que objetos nem
depfiles extras ausentes. O autoteste de duas placas não comprova taxa efetiva.
Não houve promoção de binários nem aprovação integral da biblioteca.

### Etapas 4/8: dirty tracking próprio por região [C, M]

`memory-dirty.inc` substitui a política de máscaras, refcount de logging VGA,
travessia de listeners para sync/clear e entradas de snapshot/reset antes
implementadas em `system/memory.c`. A máscara considera o estado explícito da
região, RAM/TCG e elegibilidade de migração quando o logging global está ativo.
O lifecycle global de logging continua na implementação anterior; sua substituição
e os cenários de ativação global seguem pendentes.

Uma travessia comum conserva a ordem dos listeners e retém cada FlatView durante
seus callbacks. Sync por região filtra a região solicitada; sync global visita
as regiões com máscara ativa, propagando last_stage ao listener global. Clear
intersecta os intervalos em coordenadas da região com Int128 e recalcula o offset
no espaço de endereços. Os testes usam intervalos válidos dentro da RAM; não
atribuem uma correção de overflow ao upstream por entradas fora desse contrato.

O snapshot sincroniza listeners antes de capturar/limpar o bitmap físico e
emite after-sync após a captura. RAMBlock, armazenamento de bitmaps e operações
físicas permanecem backends externos; esta etapa substitui sua política e
orquestração por região. Não acrescenta consulta de tempo real nem altera
instantes simulados: os fatores 1,00×/1,50×/2,00×/2,50×/3,00× continuam sendo
um requisito do ritmo global entre tempo virtual e hospedeiro.

O fixture acrescenta dois aliases parciais de RAM, uma RAM distinta e uma região
IO sem logging. Três listeners verificam ordem/prioridade, nesting de VGA sem
republicação intermediária, clipping de dois trechos, intervalo vazio, lacuna,
filtro por região e sync global com last_stage false/true. Três snapshots reais
conferem cada página, consultas repetidas, limpeza do bitmap vivo, preservação
de snapshot anterior e reset seletivo de uma página sem apagar outra.

Candidata e upstream passaram em **174.713 verificações/76 snapshots**, digest
de mapas **b1138635a3d32dad**, com fixture compilado e objetos externos à
memória idênticos. Os casos novos são equivalentes. As diferenças anteriores
de replay coalescido e retenção de cache continuam explícitas na referência.

Composição atual: **100 outputs, 81 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 737 inclusões**. O gate
`verify_mcu_profile.py --dirty-contracts`, junto aos contratos anteriores, exige
a unidade compilada, ausência das implementações antigas e execução comparada
do fixture. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-dirty-*.json`.

Lifecycle global de logging, IOMMU, wrappers de RAM, estruturas/cabeçalhos e
demais partes de memory.c continuam com dependências pendentes. Integração
completa ao Core, desligamento completo e aceite até 3,00× permanecem pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-dirty{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes, inclusão própria compilada,
sem inputs mais novos que objetos nem depfiles extras ausentes. O autoteste de
duas placas é funcional e não comprova taxa efetiva. Não houve promoção de
binários nem aprovação integral da biblioteca.

### Etapas 4/8: lifecycle global próprio de dirty logging [C, M]

`memory-dirty-global.inc` substitui ativação/parada global, rollback dos
listeners, gestão de motivos simultâneos, parada adiada e entradas públicas
de sync/after-sync antes implementados em `system/memory.c`. A primeira
ativação publica a máscara antes dos callbacks e atualiza os mapas após seu
sucesso. Uma falha desfaz os listeners anteriores em ordem reversa e restaura
a máscara; o listener que falhou continua responsável pela própria limpeza.
Listeners com apenas stop também participam do rollback, conforme o contrato
anterior. Adicionar motivos já ativos não reinicia listeners nem mapas.

A última parada publica os mapas sem logging global antes dos callbacks
stop, em ordem reversa. Durante pausa, os motivos de parada são acumulados
em um único hook de runstate. Retomada executa a parada; start pode cancelar
motivos pendentes, executar os demais e remover o hook. Um start disjunto
pode concluir a parada antiga e iniciar uma sessão nova. O serviço de runstate
continua externo; esta camada não consulta relógios nem muda tempo virtual.

O fixture injeta falha no primeiro e em um listener intermediário, verifica
propagação de erro/rollback/máscara e ausência de republicação em falha. Cobre
três motivos simultâneos, RAM migrável/não migrável, replay de listener durante
logging ativo, parada parcial/imediata, acúmulo durante pausa, notificação
false sem execução, retomada e notificação repetida após remoção do hook.
Cancelamento parcial/total e reinício com motivo disjunto também são conferidos.
São notificações controladas de runstate no fixture, sem iniciar a vCPU;
não constituem benchmark de pausa/retomada do firmware com logging ativo.

Candidata e upstream passaram em **174.815 verificações/76 snapshots**, digest
**b1138635a3d32dad**, com fixture compilado e objetos externos à memória idênticos.
Os novos casos são equivalentes; as duas diferenças anteriores de replay
coalescido e retenção de cache seguem explícitas na referência.

Composição atual: **101 outputs, 82 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 738 inclusões**. Use
`verify_mcu_profile.py --global-dirty-contracts` junto aos contratos anteriores.
O gate exige a inclusão compilada, ausência das implementações globais antigas
e cobertura comparada. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-dirty-global-*.json`.

Bitmaps físicos, RAMBlock, IOMMU, wrappers restantes, estruturas/cabeçalhos e
outras partes de memory.c continuam dependências pendentes. Não há aceite
específico para KVM. Integração completa ao Core, desligamento completo e
validação dos fatores 1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-dirty-global{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes, a unidade própria compilada,
sem inputs mais novos que objetos nem depfiles extras ausentes. O autoteste de
duas placas não comprova taxa efetiva. Não houve promoção de binários nem
aprovação integral da biblioteca.

### Etapas 4/8: ponte RAM própria por região e construtores registrados [C, M]

`memory-ram.inc` substitui as entradas de ponteiro/fd, tradução host→região,
endereço RAM, resize, msync/writeback e construtores RAM/ROM com registro antes
implementados em `system/memory.c`. Uma resolução comum de aliases acumula
offsets para o ponteiro e conserva a proteção RCU; a consulta de endereço RAM
continua direta, retornando inválido para uma região alias sem RAMBlock próprio.
Host lookup conserva offset relativo ao bloco e retorna a região original,
não uma de suas projeções por alias.

Construtores compartilham a etapa de registro após alocação bem-sucedida.
O backend VMState recebe DeviceState ou NULL e fornece identidade/migrabilidade;
alocador, RAMBlock, mapping, resize físico e VMState continuam externos.
Falha de alocação não foi injetada. guest_memfd foi composto/compilado, mas seu
backend exige KVM e não recebeu aceite runtime neste perfil Windows/TCG.

O fixture verifica aliases de dois níveis, mudança de offset, escrita por
ponteiro com preservação de bytes vizinhos, tradução host em cinco posições
incluindo último byte e ausência de associação para um endereço fora da RAM.
FD anônimo e sync/writeback sem backing file são exercitados; não se afirma
validação de persistência de arquivo/pmem nem de FD positivo nesta campanha.

Resize real cresce, reduz e muda tamanho dentro do mesmo alinhamento físico,
conferindo callbacks, dados retidos e acessos antes/depois da alteração do mapa.
Tentativas de resize de bloco fixo e acima do máximo retornam erro; a segunda
preserva a mesma FlatView, tamanho e ausência de callback. Seis construtores
RAM/ROM/ROM-device, com NULL ou DeviceState, verificam identidade VMState,
migrabilidade, dono, ponteiro e atributos. Finalização do dono passa por RCU.

Candidata e upstream passaram em **174.899 verificações/76 snapshots**, digest
**b1138635a3d32dad**, com fixture compilado e objetos externos à memória idênticos.
Os casos novos são equivalentes; as duas diferenças anteriores de replay
coalescido e retenção de cache seguem explícitas na referência.

Composição atual: **102 outputs, 83 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 739 inclusões**. Use
`verify_mcu_profile.py --ram-services-contracts` junto aos contratos anteriores.
O gate exige a inclusão compilada, ausência das implementações antigas e
cobertura comparada. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-ram-*.json`.

IOMMU, discard managers, estruturas/cabeçalhos e outras partes de memory.c
continuam pendentes, além dos backends físicos. Esta ponte não introduz relógio
de hospedeiro nem muda instantes simulados. Integração completa ao Core,
desligamento completo e aceite dos fatores 1,00×/1,50×/2,00×/2,50×/3,00×
continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-ram{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes, a unidade própria compilada,
sem inputs mais novos que objetos nem depfiles extras ausentes. O autoteste de
duas placas não comprova taxa efetiva. Não houve promoção de binários nem
aprovação integral da biblioteca.

### Etapas 4/8: política e lifecycle próprios de regiões IOMMU [C, M]

`memory-iommu.inc` substitui bootstrap/construção, agregação de flags de
notifiers, registro/remoção, entrega/filtros/recorte, replay e métodos opcionais
antes implementados em `system/memory.c`. O TypeInfo seleciona o bootstrap
próprio por uma troca exata de identificador; inicialização comum e QOM continuam
nas interfaces existentes. Aliases encadeados resolvem o destino sem transformar
os intervalos do notifier, preservando a convenção anterior.

Registro insere o observer antes de consultar a nova união de flags. Uma rejeição
propaga erro e desfaz sua associação, conservando a máscara anterior. Flags
idênticas não repetem o callback. Remoção recalcula a união; mantém a convenção
anterior de não propagar erro do callback de remoção, sem afirmar correção desse
cenário excepcional. Entrega conserva ordem do mais novo para o mais antigo,
filtra índice/evento/intervalo e copia a entrada antes de recortar invalidações
DEVIOTLB. O endereço traduzido permanece conforme o evento recebido.

Replay seleciona o callback do dispositivo quando presente. Caso contrário,
consulta cada página da região inteira com IOMMU_NONE e o índice do notifier,
entregando traduções com permissões válidas; interrompe antes de wrap de 64 bits.
O dispositivo fornece a tradução, tamanho mínimo, atributos e índices quando
implementa esses métodos; os defaults anteriores permanecem disponíveis.

Dois tipos IOMMU concretos no fixture verificam defaults, atributos customizados,
registro sem hook de flags, dois aliases, rejeição de registro e sete transições
de flags incluindo a tentativa rejeitada. Seis observers conferem filtros,
ordem de MAP/UNMAP, recorte sem alterar o evento original e invalidação completa
do intervalo. Quatro replays cobrem página padrão, tamanho customizado,
override sem tradução genérica e duas páginas até o limite de 64 bits.
Logging global de migração também reconhece IOMMU sem habilitar logging CODE.

Candidata e upstream passaram em **174.999 verificações/76 snapshots**, digest
**b1138635a3d32dad**, com fixture compilado e objetos externos à memória idênticos.
Os casos novos são equivalentes; as diferenças anteriores de replay coalescido
e retenção de cache permanecem explícitas na referência.

Composição atual: **103 outputs, 84 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 740 inclusões**. Use
`verify_mcu_profile.py --iommu-contracts` junto aos contratos anteriores. O gate
exige a unidade compilada, seleção do bootstrap próprio, ausência das rotinas
antigas e fixture comparado. O gate de construção comum passa a conferir sua
chamada na unidade IOMMU quando essa substituição está selecionada.
Dados brutos em `engine/benchmarks/results/2026-12-18-memory-iommu-*.json`.

Tradução física de IOMMU, discard managers, estruturas/TypeInfos/cabeçalhos e
backends continuam pendentes. Estes testes de política não são aceite de um
dispositivo IOMMU real nem de KVM. A camada não consulta relógio de hospedeiro
nem muda instantes simulados. Integração completa ao Core, desligamento completo
e aceite dos fatores 1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-iommu{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes, a unidade própria compilada,
sem inputs mais novos que objetos nem depfiles extras ausentes. O autoteste de
duas placas não comprova taxa efetiva. Não houve promoção de binários nem
aprovação integral da biblioteca.

### Etapas 4/8: ponte discard e validação própria de tradução física IOMMU [C, M]

`memory-discard.inc` e `memory-iommu-translate.inc` substituem associação de
RamDiscardManager, delegação de granularidade/população/replay/listeners e
validação/exportação de tradução para RAM antes implementadas em `memory.c`.
A ponte conserva a interface QOM e exige os callbacks obrigatórios; a lógica
de população, coordenação de listeners e descarte físico pertence ao backend
de cada manager, que não foi substituído nesta etapa.

Tradução usa o espaço físico global existente, confere RAM, consulta população
quando há manager e depois verifica a granularidade do intervalo traduzido.
Somente após sucesso publica ponteiro do host, endereço RAM e readonly da região
ou permissão da entrada. O indicador has_discard é informação separada: começa
false e passa a true quando encontra um manager, inclusive se uma verificação
posterior falha. O marcador outputs=atomic do fixture refere-se aos três outputs
de dados, não a esse indicador de presença. A busca física e RAMBlock continuam
backends; não houve ampliação para espaços físicos arbitrários.

Um manager QOM concreto de teste oferece quatro páginas alternadamente
populadas/descartadas. O fixture confere consultas desalinhadas, replay de ambas
as classes com clipping, propagação de erro no primeiro callback sem visitar
o seguinte, registro de listener com replay inicial, remoção e finalização do
manager uma vez após desassociação. Esse manager controlado não executa
desalocação física nem substitui virtio-mem ou outro dispositivo real.

Um mapa temporário no espaço físico real contém RAM, alias parcial, RAM readonly,
RAM gerenciada e MMIO. Seis traduções válidas percorrem as **16 combinações** dos
quatro outputs opcionais, conferindo ponteiro/offset/endereço/permissões e
indicador de manager. Cinco falhas cobrem MMIO, lacuna, alias menor que a página,
RAM descartada e RAM gerenciada com granularidade incompatível. Em cada falha,
ponteiro/endereço/readonly permanecem sentinelas; o indicador de manager mantém
seu significado. A última falha também confere a consulta de população antes
do erro de granularidade.

Candidata e upstream passaram em **175.670 verificações/76 snapshots**, digest
**b1138635a3d32dad**, com fixture compilado e objetos externos à memória idênticos.
Os casos novos são equivalentes; as diferenças anteriores de replay coalescido
e retenção de cache seguem explícitas na referência.

Composição atual: **105 outputs, 86 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 742 inclusões**. Use
`verify_mcu_profile.py --discard-contracts` junto aos contratos anteriores.
O gate exige as duas unidades compiladas, ausência das rotinas antigas e
fixture comparado. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-discard-*.json`.

Estruturas/macros/helpers, TypeInfos/cabeçalhos, backends físicos e demais
dependências permanecem pendentes; o aviso histórico de memory.c continua.
Não há aceite específico de IOMMU/manager real nem KVM. A camada não consulta
relógio do hospedeiro nem muda instantes simulados. Integração completa ao Core,
desligamento completo e aceite dos fatores 1,00×/1,50×/2,00×/2,50×/3,00×
continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-discard{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes, as duas unidades próprias
compiladas, sem inputs mais novos que objetos nem depfiles extras ausentes.
O autoteste de duas placas não comprova taxa efetiva. Não houve promoção de
binários nem aprovação integral da biblioteca.

### Etapas 4/8: estruturas privadas e notificações tipadas próprias [C, M]

`memory-private.inc` e `memory-notifications.inc` substituem as estruturas e
helpers privados de intervalos/mapas/eventos, conversão de seções e macros
variádicas de notificação antes existentes em `memory.c`. A inspeção do worktree
encontrou os corpos desses tipos somente nessa unidade; os cabeçalhos públicos
guardam declarações opacas. Os layouts privados foram reorganizados, com
intervalo próprio LqemuMemorySpan e inicializadores designados, sem modificar
os cabeçalhos públicos nesta etapa.

Intervalos usam extremos Int128, inclusive origens negativas de aliases e fim
2^64. A interseção conserva eventos de tamanho zero como pontos no início ou
interior de um intervalo não vazio, exclui seu fim e não faz dois vazios se
intersectarem. Os consumidores próprios passam a usar os helpers novos.
Seções continuam emprestadas da vista retida pelo chamador, com coordenadas e
atributos explícitos; a conversão não acrescenta referências ou avança tempo.

Funções tipadas substituem os callbacks selecionados pelas macros antigas.
Mapping/logging conservam as direções de associação/remoção, coalescing usa
add forward/del reverse, eventfd usa add reverse/del forward e begin/commit
continuam globais em ordem forward. Callbacks ausentes são ignorados. Cada
notificação usa a vista do AddressSpace no momento correspondente, preservando
o contexto anterior durante publicação; não foi acrescentada mutação de
membership de listeners durante callbacks como contrato suportado.

O fixture acrescenta dois espaços e quatro listeners, incluindo callbacks
ausentes e um listener global de outro espaço. Confere ordem e payload de
remoção/adição com readonly/nonvolatile/unmergeable, máscaras exatas em dois
eventos de logging de RAM, coalescing e eventfds de MMIO. Transação aninhada
vazia não notifica. Quatro posições de evento zero verificam início, último
byte, fim exclusivo e ponto posterior, com dois registros projetados e remoção
sem notificações espúrias. Os fixtures anteriores continuam cobrindo aliases,
extremos 64 bits, cópias retidas e acessos reais.

Candidata e upstream passaram em **175.838 verificações/76 snapshots**, digest
**b1138635a3d32dad**, com fixture compilado e objetos externos à memória idênticos,
apesar dos layouts privados distintos nas duas implementações. Os casos novos
são equivalentes; as diferenças anteriores de replay coalescido e retenção de
cache seguem explícitas na referência.

Composição atual: **107 outputs, 88 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 744 inclusões**. Use
`verify_mcu_profile.py --support-contracts` junto aos contratos anteriores.
O gate exige as duas unidades compiladas, ausência do suporte antigo em memory.c
e ausência de referências aos helpers/macros antigos em todas as inclusões
próprias compiladas. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-support-*.json`.

Getters/registro de tipos/globais restantes, cabeçalhos públicos e backends
continuam pendentes, com aviso histórico em memory.c. Esta campanha não prova
desempenho, ABI pública nova nem aceite de IOMMU/manager real/KVM. A camada não
consulta relógio do hospedeiro. Integração completa ao Core, desligamento completo
e aceite dos fatores 1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-support{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
confirmou somente memory.c alterado entre fontes, as duas inclusões novas e os
consumidores próprios atualizados, sem inputs mais novos que objetos nem depfiles
extras ausentes. O autoteste de duas placas não comprova taxa efetiva. Não houve
promoção de binários nem aprovação integral da biblioteca.

### Etapas 4/8: unidade principal de memória inteiramente própria [C, M]

`memory-runtime.c` é a unidade principal do projeto instalada byte a byte no
caminho compilado `system/memory.c`. Ela compõe as **26 inclusões próprias**,
declara o estado compartilhado e registra os três tipos QOM por uma tabela
estática própria e um loop de registro. Os dois getters restantes, alinhamento
e associação ao grafo, passam para `memory-region-state.inc`. Os símbolos de
timing de leitura continuam disponíveis para consumidores retidos.

O compositor instala diretamente esse fonte e enumera suas inclusões próprias
para o plano/manifesto. Foram retirados os recortes históricos do corpo de
memória do plano atual. Preflight/check continuam protegendo todos os outputs;
o original do upstream permanece acessível no Git e é usado como referência
do fixture. O fonte compilado agora tem SPDX GPL-3.0-or-later e seu hash coincide
com o arquivo do projeto, sem o aviso histórico do corpo substituído.

O gate `--runtime-contracts` exige essa igualdade de bytes/hash, o input do
projeto no manifesto, proveniência do fonte compilado, registro próprio e
getters na unidade de estado. O gate anterior continua exigindo o aviso quando
o perfil contém o corpo legado; a exceção atual depende da prova positiva da
substituição integral do fonte. Isso não aprova os cabeçalhos nem a DLL completa.

O novo fixture confere nomes, três pais e abstração dos tipos MemoryRegion,
IOMMUMemoryRegion e RamDiscardManager; instancia MemoryRegion e consulta
propriedades/default de alinhamento. Confere a interface de manager concreta
usada pelos testes anteriores. Duas camadas de alias demonstram associação
indireta no grafo, permanência dessa associação com alias desabilitado e perda
de visibilidade na vista; remoção desfaz as associações. Mapeamento direto e
remoção também são conferidos. Alinhamento positivo/file-backed e CONFIG_FUZZ
não receberam aceite runtime específico nesta campanha.

Candidata e upstream passaram em **175.862 verificações/76 snapshots**, digest
**b1138635a3d32dad**, com fixture compilado e objetos externos à memória idênticos.
Os casos novos são equivalentes; as diferenças anteriores de replay coalescido
e retenção de cache seguem explícitas na referência.

Composição continua em **107 outputs, 88 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 744 inclusões**. O caminho de compilação
é o mesmo; mudou a origem integral do conteúdo de memory.c. Use
`verify_mcu_profile.py --runtime-contracts` junto aos contratos anteriores.
Dados brutos em `engine/benchmarks/results/2026-12-18-memory-runtime-*.json`.

Dependências conhecidas permanecem: `include/exec/memory.h` em **137 objetos**,
`include/exec/memory-internal.h` em **três**, além de QOM, busca/alocação de RAM,
bitmap físico, TCG e outras camadas. Seus hashes ficam no aceite atual; aprovação
integral de cabeçalhos/backends continua pendente. Esta etapa não declara a
biblioteca livre das dependências auditadas. Integração completa ao Core,
desligamento completo e aceite dos fatores 1,00×/1,50×/2,00×/2,50×/3,00×
continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-runtime{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O inventário
comparado confirmou somente memory.c alterado entre fontes, mais os getters na
inclusão de estado, sem inputs mais novos que objetos nem depfiles extras ausentes.
O gate de HMP conserva a comparação de símbolos em objeto/DLL/EXE e dispensa o
comentário do recorte antigo apenas quando a unidade própria é comprovada.
GDB/controle foram medidos nos binários atuais; a repetição do gate após esse
ajuste reutilizou essa evidência com hashes idênticos. O autoteste de duas placas
não comprova taxa efetiva. Não houve promoção de binários nem aprovação integral
da biblioteca.

### Etapas 4/8: fronteira pública de memória e raízes físicas próprias [C, M]

`include/exec/memory.h` passa a compor os cabeçalhos próprios de tipos, declarações
e helpers inline `lqemu-memory-{types,api,inline}.h`. `address-spaces.h` também é
próprio. Os nomes, assinaturas, valores de flags e layouts são contratos de
compatibilidade com consumidores retidos. Os corpos inline foram implementados
na unidade própria, incluindo classificação de regiões, resolução iterativa de
aliases IOMMU, igualdade de seções, leitura direta/continuação, cache de byte e
bloco, inicialização de observers/cache e conversão de endian. A declaração HMP
mtree_info sai dessa interface do perfil MCU.

O contador de epoch conserva a convenção existente de atualização serializada,
sem acrescentar RMW atômico no hotpath. Hints continuam em tempo virtual. Fast
path de cache escalar preserva o armazenamento de result do chamador; caminhos
lentos propagam status. Igualdade de seções mantém a exclusão do flag unmergeable
do contrato anterior. Inicializadores de notifier/listener/cache só modificam
os campos de seu contrato, preservando os demais. Tradução continua exigindo
proteção RCU do chamador; leitura direta mantém a própria região crítica.

Antes da instalação, `memory-header-test.c` foi compilado, ligado e executado
no produtor anterior. EXE/DLL, executável do fixture e cabeçalhos anteriores
foram preservados em `dist-runtime-before-api`. O mesmo fixture congelado passou
na candidata em **853 verificações**, digest **875b1312ae3e3db3**, com **170 medidas
de tamanho/offset idênticas**. Inclui todos os campos de MemoryRegion e dos
demais registros principais, inclusive os hints adicionados pelo LasecSimul.

O oráculo cobre 24 combinações de largura/endian/offset de cache com bytes
vizinhos, sentinel de result e NULL; matriz de 64 estados de classificação,
campos de igualdade, init parcial, aliases IOMMU, epoch com wrap e endian de
dispositivo. Leituras constantes/variáveis, tamanho zero, RAM, MMIO com atributos,
erro, intervalo que cruza lacuna e cache lento de leitura/escrita são conferidos.
Não há aceite específico de host/target big endian, CONFIG_FUZZ, POSIX ou KVM.

Cabeçalhos afetam muitos objetos: os produtores anterior e novo usam seus
próprios objetos recompilados. O oráculo específico compara comportamento/layout
entre esses produtores. Em separado, o fixture completo de topologia continua
comparando candidata e memory.c upstream com os mesmos objetos externos atuais:
**175.862 verificações/76 snapshots**, digest **b1138635a3d32dad**. Ele também usa
o cabeçalho novo na referência e não substitui o oráculo específico de inlines.
As duas diferenças anteriores de replay coalescido/cache seguem explícitas.

`--memory-api-contracts`, com referência/aceite/diretório preservado, acrescenta
o gate de `verify_memory_api.py`: exige cinco cabeçalhos compilados a partir dos
bytes do projeto, counts de consumidores, identidade dos produtores, fonte do
fixture, 170 medidas e resultados, hashes dos helpers retidos e reexecução real
do executável anterior. O produtor anterior corresponde ao aceite memory-runtime.

Composição atual: **112 outputs, 93 compilados e 51 entradas de exclusão**;
inventário: **710 objetos, 709 fontes e 747 inclusões**. memory.h e seus três
módulos próprios estão em **137 objetos** cada; address-spaces.h em **32**.
Houve recompilação ampla e nova ligação de EXE/DLL. Fontes C de produção ficam
iguais; a substituição está nos cabeçalhos. Dados brutos em
`engine/benchmarks/results/2026-12-18-memory-api-*.json`.

Os três templates memory_ldst*.h.inc mantêm seus avisos LGPL-2.1-or-later e seus
hashes; não foram reetiquetados nem declarados próprios. memory-internal.h,
QOM, backends físicos/TCG e outras dependências continuam externos ou pendentes.
Esta etapa não aprova a DLL inteira. Integração completa ao Core, desligamento
completo e aceite dos fatores 1,00×/1,50×/2,00×/2,50×/3,00× continuam pendentes.

Aceite em `engine/integration/qemu-static/results/2026-12-18-memory-api{,-runtime}.json`:
**56/56 comparações de firmware**, seis recargas/**109 verificações**, seis casos
GDB, autoteste de duas placas, controles ampliados, I/O threads/IOCP, contratos
de migração/replicação/cabeçalho e **21/21 testes** do motor passaram. O gate
reexecutou o fixture do produtor anterior, confirmou 853 verificações/170 medidas
e cruzou os cinco cabeçalhos com manifesto/inventário/consumidores atuais.
Não há inputs mais novos que objetos nem depfiles extras ausentes. O autoteste
de duas placas não comprova taxa efetiva. Não houve promoção de binários nem
aprovação integral da biblioteca.

## Perfil MCU sem protocolo NBD — 18/12/2026

O protocolo de bloco em rede não participa da execução de firmware Cortex-M.
O perfil composto agora exclui `nbd/client.c`, `client-connection.c`, `common.c`,
`server.c`, `block/nbd.c` e `blockdev-nbd.c`. Os avisos dos três primeiros
componentes históricos client/common/server restringem a licença à versão 2;
esses fontes foram excluídos, sem reetiquetar seus avisos. O trace NBD gerado
também deixa de entrar na ligação.

`no-nbd.c`, próprio/GPL-3.0-or-later, fornece somente a recusa dos quatro
comandos QMP de servidor. Não cria listener, cliente, worker, export ou estado
de protocolo. O driver cliente NBD e o registro do export NBD saem do perfil;
`block-export-add type=nbd` falha antes de buscar o nó ou alocar recursos.
As declarações das duas corrotinas de conexão foram removidas da entrada do
gerador, eliminando também os wrappers sem consumidor. O bloco genérico e a
infraestrutura genérica de exports permanecem dependências externas.

O inventário atual contém **704 objetos, 703 fontes e 744 inclusões**,
contra 710/709/747 no aceite anterior. `block/nbd.h`, `nbd/nbd-internal.h` e
`nbd/trace.h` não aparecem entre as inclusões compiladas. O compositor tem
**117 outputs, 97 compilados e 57 entradas de exclusão**. Não há inputs mais
novos que objetos nem objetos extras sem depfile. O cabeçalho genérico de
corrotinas, ainda externo, foi recompilado em cinco objetos.

O produtor anterior, preservado em `dist-api-before-nbd`, corresponde pelos
hashes ao aceite `memory-api.json`. O mesmo fixture de QMP/arquivos confirma
que ele consegue iniciar o servidor, criar e consultar um export NBD real,
parar e limpar, tanto em threads quanto em IOCP. Na candidata, **18 recusas**
cobrem início inet repetido, início por fd/TLS inexistentes, add/remove/stop,
export e driver de bloco. Os nós permanecem iguais, exports ficam vazios e a
porta continua disponível. Depois das recusas, cópias locais de **256 KiB**
passam nos dois modos, com comparação integral dos bytes.

O gate `verify_no_nbd.py`, chamado por `--nbd-reference` no verificador composto,
cruza fontes/cabeçalhos, proveniência da unidade própria, identidade dos
produtores e do fixture, exports positivos anteriores, recusas atuais e símbolos
ligados. Exige símbolos do protocolo na DLL anterior e ausência dos símbolos
`nbd_*` na DLL e no EXE atuais, preservando os comandos de recusa e o export
genérico. Ensaios negativos com fonte e cabeçalho reinseridos foram recusados.

Os dados desta etapa usam o prefixo
`engine/benchmarks/results/2026-12-18-no-nbd-`; os aceites compostos são
`engine/integration/qemu-static/results/2026-12-18-no-nbd{,-runtime}.json`.
Esta exclusão não altera o relógio virtual, não promove binários e não aprova
a biblioteca inteira. Integração completa ao Core, desligamento completo,
seletor e medição efetiva de **1,00×/1,50×/2,00×/2,50×/3,00×** continuam pendentes.

O aceite composto passou **56/56 comparações de firmware**, seis recargas com
**109 verificações**, seis casos GDB, autoteste de duas placas, controles QMP,
os cinco contratos de migração/replicação e **21/21 testes** do motor. Os
contratos de memória preservam **175.862 verificações/76 snapshots** e digest
`b1138635a3d32dad`, com as duas diferenças históricas já documentadas. O
oráculo de API preserva **853 verificações/170 medidas**, digest
`875b1312ae3e3db3`, incluindo reexecução do produtor anterior de cabeçalhos.
O autoteste de duas placas continua sendo funcional, sem aceite de taxa efetiva.

## Frontend Cortex-M sem runtime/decoder NEON — 18/12/2026

O perfil MCU não precisa do runtime NEON de `target/arm/tcg/neon_helper.c`,
cujo aviso restringe a licença à GNU GPL v2. A exclusão agora retira esse fonte
e `translate-neon.c`, além das três entradas decodetree NEON. Saem **158
declarações de helpers** e os respectivos registros da tabela gerada em
`translate.c`. Não foram criados helpers de sucesso fictício ou emulação
substituta de NEON.

O tradutor deixa de chamar os três decodificadores NEON. A realização da CPU
recusa explicitamente modelos fora do perfil Cortex-M ou com NEON, antes de
concluir sua inicialização. Isso impede executar um Cortex-A com instruções
silenciosamente ausentes. Os modelos continuaram disponíveis no produtor
anterior: o teste confirmou Cortex-A9, Cortex-A9 sem NEON/VFP-D32 e ARM926
realizados, consultados por QMP e encerrados. Os mesmos três pedidos são
recusados na candidata, com erro específico do perfil MCU.

`gengvec.c` foi projetado para conservar os quatro geradores de arredondamento
escalar usados pelo tradutor e os dois geradores insert usados por MVE, com
seus auxiliares. Esses corpos, assim como o frontend retido, **mantêm seus
avisos LGPL originais**; não foram reetiquetados como implementação própria.
`vec_helper.c`, o FPU e MVE permanecem dependências compatíveis externas.
Não há aceite runtime específico de MVE nem afirmação de cobertura de toda a
ISA ARM. A exclusão de NEON não equivale a excluir todo símbolo chamado neon
nos helpers compatíveis retidos.

O firmware novo `cpu_profile.c` verifica três operações FPU (produto/soma,
divisão e raiz) e duas DSP (adição em lanes e saturação). Em seguida executa
três encodings Thumb-2 NEON: VADD.I8, VLD1.8 e VCADD.F32. O handler confere
os status exatos das falhas, limpa CFSR e retoma na instrução seguinte. Os dois
primeiros geram **UNDEFINSTR/0x00010000**; o terceiro gera
**NOCP/0x00080000** nesse Cortex-M4. Não se tratou toda instrução inválida como
uma única classe de falha.

`test_cpu_profile.py` compara esse firmware e o benchmark existente de biquad,
raiz e divisão, em três rodadas nos dois produtores: **12 execuções** com as
três primeiras linhas idênticas, via biblioteca/fibra confirmada. O fixture
inicial de HardFault foi corrigido antes do aceite: os registradores básicos
ficam no início do frame também com FPU ativo, sem somar 72 ao ponteiro.
O firmware final e o teste final têm seus hashes registrados no relatório.

O gate `verify_cpu_profile.py`, acionado por `--cpu-profile`, cruza os
binários anteriores com o aceite `no-nbd.json`. O inventário arquivado em
`dist-nbd-before-neon/inventory.json` precisa ter o hash registrado nesse
aceite; o cabeçalho anterior `target/arm/helper.h` precisa corresponder ao
inventário. A diferença de declarações identifica os 158 helpers: todos precisam
existir na DLL anterior e estar ausentes no EXE e DLL atuais, assim como os
três decodificadores. Os geradores compartilhados e o FPU precisam permanecer.
O gate também confere identidades dos fixtures, firmwares, produtores, modelos
de CPU, resultados, rodadas e confirmação de execução na fibra.

Inventário atual: **702 objetos, 701 fontes e 744 inclusões**. Composição:
**122 outputs, 101 compilados e 59 entradas de exclusão**. A API própria de
memória passa de 137 para **135 consumidores** pela saída dos dois fontes
NEON; o gate calcula somente esse delta explícito e exige a exclusão de ambos,
preservando os hashes, SPDX, layouts, contagens e reexecução do oráculo anterior.
As raízes físicas continuam em 32 objetos. Não há inputs mais novos que objetos
nem objetos extras sem depfile.

Evidências em `engine/benchmarks/results/2026-12-18-no-neon-*` e aceites em
`engine/integration/qemu-static/results/2026-12-18-no-neon{,-runtime}.json`.
Esta etapa não promove binários, não aprova a DLL completa e não conclui
integração ao Core ou desligamento completo. O fator de velocidade continua
externo ao relógio nominal do MCU; seletor, medição e aceite do sistema inteiro
em **1,00×/1,50×/2,00×/2,50×/3,00×** continuam pendentes.

O aceite composto passou **56/56 comparações gerais de firmware**, seis
recargas/**109 verificações**, seis casos GDB, autoteste de duas placas,
controles QMP incluindo as 18 recusas NBD, I/O threads/IOCP, os cinco contratos
de migração/replicação, **175.862 verificações de memória/76 snapshots**,
**853 de API/170 medidas de layout** com reexecução do produtor anterior de
cabeçalhos e **21/21 testes** do motor. Os digests de memória e API continuam
`b1138635a3d32dad` e `875b1312ae3e3db3`; as duas diferenças históricas já
documentadas seguem explícitas. Os 12 testes específicos de CPU acrescentam
evidência de FPU/DSP/faults, sem converter esses testes em aceite de desempenho.

## Avisos efetivos e exclusão de CXL/eBPF/SMBIOS — 18/12/2026

O classificador histórico `licencas2.py` tratava avisos “either version 2 or
(at your option) version 3” como GPL-2.0-only por não encontrar a palavra
“later”. Isso produzia falsos positivos em copy-on-read, throttle/throttle-groups,
util/throttle e ui/spice-module/ui/util. A alternativa explícita versão 3
precisa ser preservada; não se deve reescrever esses fontes por esse diagnóstico.
Os avisos e hashes históricos não foram alterados ou reetiquetados.

`license_notices.py` agora distingue versão 2 somente, versão 2 ou posterior,
versão 2 ou versão 3, LGPL, cláusula histórica, expressões SPDX e avisos sem
resolução. Linux-syscall-note continua na expressão e pede revisão própria;
não foi tratado como GPL-2.0-only sem exceção nem aprovado automaticamente.
Seis testes de classificação passaram. O script histórico usa o classificador
compartilhado, corrigindo também futuras execuções daquele diagnóstico.

O auditor `audit_notices.py` percorre o inventário real, sem adivinhar fontes
pelo nome dos objetos. Exige o hash do inventário registrado no aceite, os
hashes de EXE/DLL e os bytes de cada fonte/cabeçalho iguais aos compilados.
Guarda ainda hashes do classificador e do LICENSE, casos gerados e objetos não
resolvidos. Aviso ausente, copyright sem licença, expressão com exceção e
outros casos incertos continuam sinalizados. O relatório não aprova a licença
ou a distribuição da DLL inteira.

No produtor anterior (aceite `no-neon.json`), a classificação confirmou três
fontes com aviso restrito à versão 2: `ebpf/ebpf_rss-stub.c`,
`hw/mem/cxl_type3_stubs.c` e `hw/nvram/eeprom_at24c.c`. O relatório anterior
está em `engine/integration/qemu-static/results/2026-12-18-notice-audit.json`.
Os seis falsos positivos mencionados acima têm alternativa explícita GPL-3.0.
Outros cabeçalhos ainda exigem substituição/exclusão ou revisão.

O perfil agora exclui o stub eBPF, os stubs de host/Type 3 CXL e o stub SMBIOS.
As inclusões pesadas de virtio/PCI bridge em `machine.c` eram usadas somente
para nomes QOM em tabelas/propriedades de compatibilidade: esses nomes formais
permanecem como strings, sem os layouts de dispositivos. `vl.c` deixa de
incluir PC/x86/SMBIOS; inclui boards.h diretamente. machine.c inclui
vmstate.h diretamente para sua declaração de registro de RAM. O vhost-net
inativo deixa de incluir o modelo virtio-net completo.

`no-cxl.c`, próprio/GPL-3.0-or-later, declara as assinaturas formais da API QMP
e recusa os oito comandos sem buscar dispositivo ou criar estado. O stub
anterior retornava sucesso vazio para três injeções de evento; isso não foi
preservado como falsa funcionalidade CXL. O startup também recusa SMBIOS antes
de buscar opções ou chamar o stub antigo com assert.

O fixture real QMP compara **16 operações por produtor**: oito comandos com
argumentos mínimos e depois com opcionais/limites de inteiros/listas. No
produtor anterior, seis chamadas retornavam sucesso vazio e dez informavam
ausência de suporte. Na candidata, todas as **16 são recusadas explicitamente**.
Nós de bloco permanecem iguais; cont/stop/query-status e quit passam. O teste
também confirma recusa de `-smbios type=0`.

O gate `verify_mcu_platform.py` cruza os hashes do produtor anterior com
`no-neon.json`, o fixture e os produtores medidos, requisições/respostas,
preservação dos nós e controle MCU. Exige presença anterior e ausência atual
dos seis símbolos RSS, três funções CXL host, cfmws_ops e smbios_entry_add,
preservando a fronteira QMP própria. Fontes excluídos, cabeçalhos CXL/eBPF/
SMBIOS/virtio-net e proveniência da unidade própria são conferidos. Ensaios
negativos com fonte eBPF ou cabeçalho CXL reinseridos foram recusados.

Inventário atual: **699 objetos, 698 fontes e 725 inclusões**, contra
702/701/744. São **129 outputs, 104 compilados e 63 entradas de exclusão**.
A API de memória tem **134 consumidores**, e address-spaces.h tem **31**.
O gate conserva os limites anteriores e reconhece somente a retirada explícita
do stub CXL host adicional às duas exclusões NEON. Não há inputs mais novos
que objetos nem objetos extras sem depfile.

As evidências desta etapa usam `engine/benchmarks/results/2026-12-18-mcu-platform-*`
e `engine/integration/qemu-static/results/2026-12-18-mcu-platform{,-runtime}.json`.
EEPROM AT24C, cabeçalhos restantes e casos sem resolução continuam pendentes.
Esta etapa não promove binários nem conclui incorporação ao Core, teardown,
descritores/periféricos novos ou aceite da velocidade efetiva de **1,00× a 3,00×**.

O aceite composto passou **56/56 comparações de firmware**, seis recargas/
**109 verificações**, seis casos GDB, duas placas, controles QMP, cópias de
arquivos threads/IOCP, os cinco contratos de migração/replicação,
**175.862 verificações de memória/76 snapshots**, **853 de API/170 layouts**
com reexecução do produtor anterior e **21/21 testes** do motor. Passaram ainda
as **12 execuções FPU/DSP/faults** nos binários atuais e os seis testes de avisos.

A auditoria posterior está em
`engine/integration/qemu-static/results/2026-12-18-mcu-platform-notice-audit.json`:
**uma fonte e 12 cabeçalhos** recebem a classificação restrita à GPL v2.
A fonte é EEPROM AT24C; os cabeçalhos incluem sua API, register.h, fronteiras
virtio/migração, checksum, balloon, host-IOMMU, stats e Xen mapcache. Há também
57 entradas geradas sem aviso explícito, 147 sem aviso para análise de herança,
264 avisos sem resolução pelo classificador e seis expressões SPDX para revisão.
Esses grupos não significam automaticamente incompatibilidade ou necessidade
de reescrever todos os arquivos: o objetivo do relatório é preservar evidência
e separar decisões ainda não demonstradas. O único objeto não resolvido pelo
inventário continua sendo o recurso version.rc. Bibliotecas externas e seus
avisos continuam fora da aprovação integral desta classificação de entradas QEMU.

## Eliminação do grafo privado PCI/virtio e de RegisterInfo — 18/12/2026

A inspeção de register.h mostrou que seus quatro consumidores compilados eram
ui/util.c, pci-stub.c, virtio-md-stubs.c e kvm-stub.c, por inclusão indireta de
layouts PCI. O runtime `hw/core/register.c` nem fazia parte da biblioteca. Os
registradores STM32 usam registerfields.h próprio; não havia motivo para
reescrever o framework RegisterInfo histórico somente para eliminar esse
cabeçalho GPL-2.0-only.

Foi levantado o conjunto de símbolos definidos nos stubs e suas referências
indefinidas em todos os objetos ligados. Só query-pci tinha consumidor entre
os símbolos de ui/util, pci-stub, virtio-md-stubs e vhost-stub. O perfil retira
esses quatro fontes e mantém a consulta em `no-pci.c`, próprio/GPL-3.0-or-later,
retornando lista vazia. KVM perde somente a função de atualização de rota MSI
sem consumidores e a inclusão msi.h que trazia layouts de dispositivos; seu
restante compatível permanece. Não foram criadas réplicas desses layouts nem
substitutos que finjam executar dispositivos PCI/virtio.

Saem do inventário **dez cabeçalhos**: register.h, pci_device.h, msi.h, msix.h,
pcie_doe.h, vhost-user.h, vhost.h, virtio-bus.h, virtio-md-pci.h e virtio-pci.h.
Isso elimina quatro avisos de cabeçalho restritos à GPL v2; os outros arquivos
retirados tinham avisos compatíveis, mas traziam dependências sem uso nesse
perfil. Outros cabeçalhos PCI/virtio ainda permanecem e não foram aprovados
por essa exclusão.

`test_no_pci.py` usa QMP real nos produtores anterior e atual: três consultas
query-pci e 15 consultas virtio por produtor, incluindo fila/índice limite.
As **seis consultas PCI** continuam retornando lista vazia; as **30 recusas
virtio** preservam a ausência de suporte. O produtor anterior foi preservado
em `dist-platform-before-pci`, com hashes do aceite mcu-platform.json.

O gate `verify_no_pci.py`, acionado por `--pci-contracts`, compara identidades,
fonte do fixture, respostas e proveniência da unidade própria. Exige que os
**24 símbolos privados** existam na DLL anterior e estejam ausentes no EXE e
DLL atuais, preservando qmp_query_pci. Confere exclusões de fontes e layouts;
ensaios negativos com pci-stub.c ou register.h reinseridos foram recusados.

Composição atual: **131 outputs, 106 compilados e 67 entradas de exclusão**.
Inventário: **696 objetos, 695 fontes e 715 inclusões**. Memory.h e seus três
componentes têm **130 consumidores**, contra 134; address-spaces.h tem **27**,
contra 31. Para memória, o delta vem dos quatro fontes excluídos. Para as
raízes físicas, vem de ui/util, pci-stub, virtio-md-stubs e KVM sem MSI; vhost-stub
não consumia esse cabeçalho. O gate exige somente essa projeção completa e
preserva hashes, SPDX, layout e reexecução do produtor anterior de API.
Não há inputs mais novos que objetos nem objetos extras sem depfile.

Evidências com prefixo `engine/benchmarks/results/2026-12-18-no-pci-*` e
aceites em `engine/integration/qemu-static/results/2026-12-18-no-pci{,-runtime}.json`.
Esta etapa não promove binários nem conclui revisão integral das dependências,
integração ao Core, teardown, descritores/periféricos ou aceite de velocidade
efetiva em **1,00×/1,50×/2,00×/2,50×/3,00×**.

O aceite composto passou **56/56 comparações gerais de firmware**, seis
recargas/**109 verificações**, seis casos GDB, autoteste de duas placas,
controles ampliados, cópias threads/IOCP, cinco contratos de migração/replicação,
**175.862 verificações de memória/76 snapshots**, **853 verificações de API/170
medidas de layout**, reexecução do produtor anterior de API, **12 execuções
FPU/DSP/faults** e **21/21 testes** do motor. Os digests de memória e API continuam
`b1138635a3d32dad` e `875b1312ae3e3db3`, com as duas diferenças históricas já
explicitadas. Não houve benchmark de velocidade efetiva desse recorte.

A auditoria em `engine/integration/qemu-static/results/2026-12-18-no-pci-notice-audit.json`
cruza os bytes compilados com este aceite. Ela aponta **uma fonte e oito
cabeçalhos** com aviso restrito à versão 2: EEPROM AT24C e sua API, virtio.h,
migration/register.h, net/checksum.h, balloon.h, host_iommu_device.h, stats.h e
xen-mapcache.h. Expressões SPDX com exceção/alternativa, herança, gerados e
avisos sem resolução continuam separados. Isso não é aprovação integral da DLL
nem conclusão de todas as substituições necessárias ao LQEMU dentro do Core.

## Exclusão de serviços de VM sem consumidores MCU — 18/12/2026

Os cabeçalhos restritos à GPL v2 balloon.h, stats.h e virtio.h eram consumidos
por serviços genéricos de VM, não pelos periféricos STM32. O levantamento de
símbolos definidos e referências indefinidas em todos os objetos ligados
mostrou que, fora do grupo balloon/cryptodev/stats, seus únicos consumidores
eram os cinco marshallers QMP. Não havia dependência desses serviços nas
métricas de desempenho do Core.

O perfil retira `system/balloon.c`, `backends/cryptodev.c`,
`backends/cryptodev-builtin.c` e `stats/stats-qmp-cmds.c`. A nova unidade
`no-vm-services.c`, própria/GPL-3.0-or-later, recusa query-balloon, balloon,
query-cryptodev, query-stats e query-stats-schemas. Não registra handlers,
providers ou tipos QOM de backend, não cria filas/instâncias crypto e não
altera relógios ou propriedades de ritmo do MCU. Primitivas criptográficas
compatíveis usadas por outros subsistemas continuam retidas; isso não é uma
reescrita de AES/RSA nem um aceite desses algoritmos.

O produtor anterior em `dist-pci-before-services` corresponde pelos hashes ao
aceite no-pci.json. `test_vm_services.py` inicia nele um backend builtin real
com id probe, consulta seu registro, schema e quatro contadores. Balloon é
confirmado inativo nesse produtor, sem fingir um dispositivo ativo. São duas
passagens por 13 operações válidas: consultas, três tamanhos de balloon
(zero, um e INT64_MAX), targets vm/vcpu/cryptodev, filtros de providers/listas
vazias e schemas com/sem provider.

A candidata recusa as **26 operações QMP** com erro específico do perfil MCU.
O teste confere que os nós de bloco permanecem iguais e a CPU continua em
prelaunch, encerra normalmente e confirma recusa do tipo
cryptodev-backend-builtin pelo startup. Os caminhos QMP continuam registrados
para recusa explícita; não retornam falsas estatísticas ou uma falsa lista de
dispositivos ativos.

O gate `verify_vm_services.py`, acionado por `--vm-services-contracts`, exige
produtores e fixture corretos, objeto/schema/contadores positivos anteriores,
balloon anteriormente inativo, cobertura das 26 recusas e startup negado.
Confere a proveniência da unidade própria e os quatro fontes/sete cabeçalhos
fora do inventário. Os **16 símbolos privados** devem estar presentes na DLL
anterior e ausentes no EXE/DLL atuais; os cinco comandos próprios precisam
permanecer. Ensaios negativos com cryptodev.c ou stats.h reinseridos falharam.

Saem `sysemu/{balloon,stats,cryptodev}.h`,
`hw/virtio/{virtio,virtio-crypto}.h` e
`standard-headers/linux/{virtio_crypto,virtio_ring}.h`. Apenas três desses avisos
eram restritos à GPL v2; os outros foram excluídos por serem dependências sem
uso no perfil MCU, preservando seus avisos originais no fonte externo.

Composição: **132 outputs, 107 compilados e 71 entradas de exclusão**.
Inventário: **693 objetos, 692 fontes e 708 inclusões**. A API própria de
memória passa de 130 para **129 consumidores**, pela saída de cryptodev.c;
address-spaces.h permanece em **27**. O gate só aceita esse delta com a
exclusão completa dos quatro fontes, preservando hashes, SPDX, contratos e
oráculo anterior de API. Não há inputs mais novos que objetos ou objetos
extras sem depfile.

Os dados usam `engine/benchmarks/results/2026-12-18-no-vm-services-*` e os aceites
`engine/integration/qemu-static/results/2026-12-18-no-vm-services{,-runtime}.json`.
Esta etapa não promove binários nem conclui revisão das dependências,
integração completa ao Core, teardown, descritores/periféricos ou o aceite do
sistema inteiro em **1,00×/1,50×/2,00×/2,50×/3,00×**. As métricas futuras de
velocidade solicitada/atingida continuam sendo requisito do Core, independente
dos providers QMP de VM agora excluídos.

O aceite composto passou **56/56 comparações de firmware**, seis recargas/
**109 verificações**, seis casos GDB, duas placas, controles ampliados, I/O
threads/IOCP, cinco contratos de migração/replicação, **175.862 verificações de
memória/76 snapshots**, **853 de API/170 medidas de layout**, reexecução do
produtor anterior de API, **12 execuções FPU/DSP/faults** e **21/21 testes** do
motor. O teste específico acrescenta as 26 recusas e a referência positiva de
backend/schema/contadores; não demonstra desempenho de 3,00×.

A auditoria `results/2026-12-18-no-vm-services-notice-audit.json`, na pasta
qemu-static, aponta **uma fonte e cinco cabeçalhos** com aviso restrito à GPL v2:
EEPROM AT24C e sua API, migration/register.h, net/checksum.h,
host_iommu_device.h e xen-mapcache.h. Exceções/alternativas SPDX, herança,
gerados e avisos sem resolução seguem separados. Ainda não é aprovação
integral da biblioteca ou conclusão das etapas do LQEMU.

## HostIOMMU opaco e mapcache Xen fora do build MCU — 19/12/2026

As três inclusões de host_iommu_device.h vinham de pci.h, que usa somente o
ponteiro HostIOMMUDevice em declarações de callbacks e funções. A inclusão do
layout/classe do dispositivo de host foi substituída por uma declaração opaca.
Os consumidores continuam compilando com o mesmo contrato de ponteiro; não
foram criados layouts alternativos ou uma implementação fictícia de HostIOMMU.

physmem.c incluía xen-mapcache.h mesmo no build sem Xen. O próprio xen.h já
define xen_enabled como zero nesse contexto, mas o compilador ainda precisava
ler os stubs do cabeçalho restrito à GPL v2 para analisar os ramos mortos.
O cabeçalho e cinco trechos Xen agora são condicionados por
CONFIG_XEN_IS_POSSIBLE; a variável local len e sua atribuição, usadas somente
nesses caminhos, recebem a mesma guarda. Os corpos originais ficam no fonte
para a configuração Xen, sem reproduzir os stubs. Não houve mudança de política
da RAM, mapeamento, largura, máscaras ou temporização do perfil sem Xen.

Os avisos originais do backend físico LGPL-2.1-or-later e o preâmbulo do
cabeçalho PCI são preservados. O compositor adapta esses arquivos; não os
reetiqueta como implementação própria nem declara o backend físico inteiro
substituído. Xen ativo não foi executado nem aprovado nesta etapa.

Antes da troca, o EXE/DLL aceitos por no-vm-services.json e o inventário foram
preservados em dist-services-before-host. Os bytes anteriores de physmem.c e
pci.h foram arquivados com hashes idênticos aos do inventário aceito. Também
foi preservado o executável completo do fixture de memória anterior, conferido
pelo hash já medido em no-vm-services-contracts.json.

`verify_host_platform.py`, chamado por --host-platform-contracts e seus três
argumentos de referência, exige a identidade desses artefatos e a vinculação
do relatório anterior ao aceite. Reexecuta o oráculo completo preservado e
compara com os contratos atuais: **175.862 verificações, 76 snapshots e digest
b1138635a3d32dad**. Esse oráculo usa o backend físico anterior, enquanto a
comparação separada com memory.c upstream usa os demais objetos atuais.
As duas evidências têm escopos distintos e não foram confundidas.

O gate extrai o comando de compilação real de physmem.c e o executa em modo
somente preprocessador, retirando opções de escrita de objeto/depfile. Confirma
que xen.h foi processado, CONFIG_XEN_IS_POSSIBLE não está definido e mapcache
não foi incluído. Guarda hashes do comando e das macros, excluindo macros de
data/hora desse último hash. Um ensaio negativo forçando CONFIG_XEN em cópia
temporária dos argumentos foi recusado especificamente pelo gate de Xen.
Isso verifica a configuração aceita, sem afirmar teste de um hipervisor ativo.

Inventário: **693 objetos, 692 fontes e 706 inclusões**, contra 708 inclusões
antes. A API própria de memória conserva **129 consumidores**, e as raízes
físicas, **27**. São **134 outputs, 109 compilados e 71 entradas de exclusão**.
Não há inputs mais novos que objetos nem objetos extras sem depfile.

Evidências em `engine/benchmarks/results/2026-12-19-host-platform-*`; aceites em
`engine/integration/qemu-static/results/2026-12-19-host-platform{,-runtime}.json`.
O gate composto passou **56/56 comparações de firmware**, seis recargas/**109
verificações**, seis casos GDB, duas placas, controles QMP, I/O threads/IOCP,
cinco contratos de migração/replicação, memória/API com **853 checks/170 medidas
de layout**, reexecução dos oráculos anteriores, **12 execuções FPU/DSP/faults**
e **21/21 testes** do motor. Os digests e as duas diferenças históricas já
documentadas permanecem explícitos. Não houve promoção de binários nem
benchmark de velocidade efetiva dessa adaptação.

A auditoria `results/2026-12-19-host-platform-notice-audit.json`, em qemu-static,
aponta **uma fonte e três cabeçalhos** restritos à GPL v2: EEPROM AT24C e sua
API, migration/register.h e net/checksum.h. Outros grupos de revisão continuam
separados, sem aprovação integral da DLL. Integração ao Core, teardown,
descritores/periféricos e aceite do sistema inteiro em
**1,00×/1,50×/2,00×/2,50×/3,00×** continuam pendentes.

## Referência dos contratos de registro e rede — 19/12/2026

Antes da próxima substituição de cabeçalhos, `profile-interfaces-test.c` foi
compilado com os objetos do produtor aceito em `host-platform.json`.
O resultado preservado em `2026-12-19-profile-interfaces-reference-interfaces.json`
passou **2.138.451 verificações**, com digest **8f59c7697730bd93**:
17 assinaturas e chamadas de callbacks, registro/preparação/pendências/remoção
reais de handlers e 8.256 casos de padding Ethernet, incluindo limites,
alinhamento, bytes de guarda e preservação da entrada. O tipo AT24C está
registrado, mas nenhuma instância foi encontrada na árvore STM32F405.

O fixture mede o layout privado anterior e identifica por hash seu fonte,
objeto, executável e EXE/DLL de origem. Ainda não substitui `register.h`,
não implementa EEPROM e não valida migração ativa. Serve como referência
congelada para a próxima mudança; o aceite anterior continua sendo o último
aceite composto do produtor. A integração ao Core e o aceite dos cinco fatores
de velocidade permanecem pendentes.

## Interface privada de serialização e exclusões finais simples — 19/12/2026

`stage_mcu_interfaces.py` instala uma representação privada própria de
`SaveVMHandlers`, com aliases tipados e campos reorganizados. Não preserva o
layout binário antigo: os dois consumidores reais, `migration/savevm.c` e
`net/slirp.c`, foram recompilados. Os nomes e assinaturas necessários às
chamadas permanecem; a implementação de registro em savevm.c conserva sua
origem e licença. Não foi implementado um backend de migração ativa.

A EEPROM AT24C não instanciada pelo STM32F405 saiu do perfil. A tentativa de
`-device at24c-eeprom` é recusada como modelo inexistente. Isso não fornece uma
EEPROM substituta; I2C/dispositivos externos do motor novo continuam pendentes.
Também saíram `net/checksum.c` e os dez auxiliares Ethernet sem consumidores
ligados. A função original `eth_pad_short_frame`, usada por slirp e TAP Windows,
foi mantida byte a byte, assim como o aviso original de net/eth.c. Essa
projeção não reetiqueta código retido como implementação própria.

Antes da mudança foram preservados EXE/DLL aceitos, inventário, cabeçalho de
registro, fonte Ethernet e executável completo do fixture em
`dist-host-before-interfaces`. O gate confere os hashes e reexecuta esse
produtor antigo. Antigo e atual passam **2.138.451 verificações**, digest
**8f59c7697730bd93**, 17 callbacks tipados e **8.256 casos de padding**. O layout
privado mudou e os resultados dos contratos permaneceram iguais. O gate exige
exatamente os dois consumidores, ausência dos dois fontes/cabeçalhos excluídos,
17 símbolos antigos ausentes e os símbolos retidos presentes no EXE e na DLL.
Ensaios negativos com terceiro consumidor ou checksum.h reinserido foram
recusados, sem modificar artefatos de produção.

Inventário: **691 objetos, 690 fontes e 704 inclusões**; **137 outputs, 111
compilados e 73 entradas de exclusão**. Memória conserva 129 consumidores e as
raízes físicas, 27. O único objeto não resolvido continua sendo version.rc.
Não há inputs mais novos que objetos nem objetos extras sem depfile.

O aceite composto passou 56 comparações de firmware, seis recargas/109 checks,
seis casos GDB, duas placas, controles QMP, I/O threads/IOCP, os cinco contratos
de migração, os contratos de memória de 175.862 checks/76 snapshots, API de
memória com 853 checks/170 medidas e 21 testes do motor. Os digests e as duas
diferenças históricas de memória já documentadas permanecem explícitos.

**Ocorrência não resolvida:** a primeira campanha CPU/FP, sobreposta a outras
campanhas funcionais, falhou na comparação das linhas da última execução FP.
O runner original não preservou as linhas divergentes. A repetição sequencial
com captura de cada saída passou as 12 execuções; a observação e as saídas
ficaram em `2026-12-19-profile-interfaces-validation-observations.json`.
Não foi identificada a causa nem feita uma correção para essa divergência.
Esse resultado não aprova determinismo completo ou desempenho sob carga.

Evidências em `engine/benchmarks/results/2026-12-19-profile-interfaces-*` e
aceites em `engine/integration/qemu-static/results/2026-12-19-profile-interfaces*`.
A auditoria não aponta mais avisos simples `gpl2-only`/`historical-gpl2` neste
inventário. Permanecem **258 revisões, 142 heranças, 57 gerados e seis
expressões/exceções**, incluindo Linux-syscall-note e alternativas libfdt.
Isso não é aprovação integral de licença/distribuição. Não houve promoção de
binários. Core, teardown, descritores/periféricos e o aceite do sistema inteiro
em **1,00×/1,50×/2,00×/2,50×/3,00×** continuam pendentes.

## Junção da thread principal no Core e diagnóstico de captura — 19/12/2026

O Core destacava a thread que chama `lqemu_main`. O indicador `running=false`
era publicado quando a entrada retornava, antes de o Windows terminar a
limpeza nativa da thread, incluindo destrutores TLS da DLL. A instância podia
ser considerada parada e liberar sua vez antes dessa limpeza terminar.

`QemuProcessManager::Inproc` agora guarda a thread. Depois do retorno da
entrada, espera seu handle nativo com o prazo restante de `stop()` e executa
`join` antes de liberar a instância. Timeout nessa espera devolve false.
Se o destrutor também não conseguir encerrar, mantém o módulo e sua reserva
de instância, destacando a thread ainda viva com seu estado compartilhado.
Isso não descarrega a DLL nem demonstra encerramento de outros workers,
callbacks, contextos, CPUs, dispositivos ou RAM do QEMU.

O teste Windows/MSVC usa uma DLL própria cujos destrutores TLS esperam um
evento controlado pelo teste. Enquanto o evento não é liberado, `stop()` deve
informar timeout; depois, deve confirmar a parada, com limpeza concluída e
chamada repetida segura. O mesmo teste foi compilado com o componente Core
anterior do commit `987a28878` e falhou pela parada prematura. Essa referência
é um componente recompilado, não uma execução do emulador antigo inteiro.
O CMake de referência está em `engine/integration/inproc/thread-test-reference`.

`test_main_thread_lifecycle.py` reexecuta ambos os binários e vincula hashes do
Core, fixture, DLL de teste, fontes e aceite composto aos registros reais de
recarga. A DLL QEMU atual passou **42 verificações**, incluindo **oito junções**
da thread principal: carga sem executar, seis recargas e parada final pausada.
Os dois testes Core selecionados, qemu_process_manager e mcu_usart_monitor,
passaram. O motor independente passou **22/22**, incluindo o novo teste que
preserva a saída divergente de uma falha CPU/FP.

Na investigação da ocorrência FP anterior, 16 execuções concorrentes produziram
14 saídas iguais e duas linhas corrompidas na referência, como
`[V] 25V] 2597 1421`. Os dados estão em `2026-12-19-fp-diagnostics.json`;
essa primeira campanha não gravou a identidade do Core. Isso identifica uma
diferença nos bytes capturados, sem provar uma divergência de cálculo FP nem
que tenha a mesma causa da ocorrência inicial cujas linhas não foram salvas.

Foi adicionado `LASECSIMUL_UART_MONITOR_TRACE=1`: o Core lê bytes drenados e
contador de descarte sob o mesmo mutex. `stm32-exato.mjs` aguarda a evidência
de stderr correspondente aos bytes já consumidos, pois IPC e stderr são
streams independentes. Uma nova campanha instrumentada de 16 execuções passou
com zero descartes, sem reproduzir nem explicar a corrupção anterior.

Os testes funcionais CPU/FP agora usam `--usage 0`, evitando as consultas
síncronas de uso de CPU durante a captura, e não apresentam percentuais de CPU
como se tivessem sido medidos. O runner salva cada execução antes de validar e
inclui os valores reais/esperados na falha. O gate exige o hash do Core que
efetivamente foi iniciado, captura instrumentada sem descarte e coleta de uso
desligada. A campanha atual passou **12 execuções** com essas condições.
Essas melhorias de diagnóstico não são uma correção comprovada para a corrupção.

Aceite composto em `results/2026-12-19-main-join.json`, dentro de qemu-static;
evidências em `engine/benchmarks/results/2026-12-19-main-join-*`. Passaram as
56 comparações de firmware, recargas/MMIO, seis casos GDB, duas placas,
controles QMP, I/O e contratos anteriores de memória/API/serialização. O EXE
e a DLL QEMU permaneceram idênticos aos do aceite profile-interfaces; o Core
foi recompilado e recebeu uma nova campanha runtime. O inventário mantém
691 objetos/690 fontes/704 inclusões e a auditoria conserva os grupos de
revisão já documentados. Não houve promoção de binários ou aceite completo de
licença, teardown, integração ao Core ou velocidade efetiva de 1,00× a 3,00×.

## Retirada experimental dos contextos de tradução TCG — 19/12/2026

Depois de liberar os caches de código e as tabelas por CPU, ainda permaneciam
os contextos de tradução, pools temporários, mapas de constantes e o bloco de
restrições dos argumentos. `tcg-context-exit.inc` acrescenta sua retirada ao
perfil MCU por meio de `stage_tcg_context_exit.py`, dentro do compositor único.
Os avisos originais de tcg.c e do laço round-robin são preservados.

A opção **LASECSIMUL_LQEMU_TCG_CONTEXT_RELEASE=1** exige também RCU_STOP=1,
TCG_RELEASE=1 e CPU_TCG_RELEASE=1, todos com o prefixo LASECSIMUL_LQEMU_.
Continua desligada por padrão. A configuração validada é a biblioteca nativa
Windows x64 em modo sistema, sem plugins ou interpretador TCG. Os ramos não
suportados não habilitam essa retirada.

A thread dona limpa seu ponteiro TLS TCG enquanto a fibra encerra. A entrada
principal só libera os contextos depois da drenagem/junção RCU e de uma
liberação bem-sucedida do cache executável. Pools, contextos e mapas são
coletados por identidade antes de qualquer free, incluindo referências
compartilhadas e sufixos de listas. Os mapas são destruídos antes das áreas
para as quais suas chaves podem apontar. A tabela de contextos e o bloco de
restrições são liberados, e suas referências globais são zeradas.

Uma cadeia grande no contexto inicial recusa a retirada: um clone pode ter
resetado essa cadeia, e sua propriedade não foi demonstrada nesse caso.
O código não percorre esse possível ponteiro já liberado. Esse caso e outros
backends não recebem aprovação pela campanha atual.

Com TCG_CONTEXT_SELFTEST=1, um teste sintético dentro da DLL exercita dois
contextos com pools/mapa compartilhados, sufixo compartilhado e registro
repetido. A liberação real também é chamada novamente e deve devolver zero.
O fixture de seis recargas passou **73 verificações**, incluindo a carga sem
executar, sete instâncias executadas e oito junções nativas. O produtor
anterior, preservado em `dist-main-before-context` e vinculado ao aceite
main-join, passou **50 verificações** sem executar a nova retirada.

A contabilidade registra **6.524 bytes conhecidos** para a carga sem executar
e **103.020 bytes conhecidos** em cada instância executada desta campanha.
Esses valores somam estruturas, pools, tabela de ponteiros e restrições;
não incluem a representação interna das tabelas GLib nem representam uma
medição de redução da memória privada do processo.

`test_tcg_context_modes.py` executou quatro controles reais com duas recargas
cada: opção desligada e ausência individual de RCU_STOP, TCG_RELEASE ou
CPU_TCG_RELEASE. Todos passaram, sem retirada nem detachment TLS indevidos.
`verify_tcg_context_exit.py` exige esses controles, identidade dos produtores,
o fonte próprio efetivamente compilado, ordem dos logs e a contabilidade de
cada instância. O banco de compilação contém variantes user/system de tcg.c:
o gate seleciona o objeto ligado conforme o inventário e preprocessa seu
comando real. Exige Windows x64/LQEMU_LIBRARY e exclui user/plugins/TCI.
Um controle com a variante user não ligada foi recusado, sem alterar o build.

Aceites em `engine/integration/qemu-static/results/2026-12-19-tcg-context*`;
evidências em `engine/benchmarks/results/2026-12-19-tcg-context-*`.
O gate composto passou 56 comparações de firmware, seis recargas/MMIO com
109 checks, seis casos GDB, duas placas, I/O, QMP, contratos anteriores de
memória/API/serialização, 12 execuções CPU/FP com zero descartes observados
e 22 testes do motor. O Core não mudou nesta etapa; EXE/DLL foram recompilados.
Inventário: **691 objetos, 690 fontes e 705 inclusões**, com **138 outputs,
112 compilados e 73 exclusões**. A auditoria conserva as revisões, heranças,
gerados e expressões/exceções pendentes, sem avisos simples gpl2-only.

CPUs, dispositivos, RAM, outros metadados e o módulo continuam presentes.
Não há aprovação de FreeLibrary, teardown integral, distribuição ou velocidade
efetiva de 1,00×/1,50×/2,00×/2,50×/3,00×. A corrupção de captura anterior
também não foi declarada corrigida por esta mudança de encerramento.

## Propriedade dos nós RCU na destruição de espaços da CPU — 19/12/2026

Antes de retirar os espaços das CPUs, foi encontrada uma dupla submissão:
`cpu_address_space_destroy` chamava address_space_destroy, que já agenda a
destruição com o nó embutido no AddressSpace, e depois reutilizava esse mesmo
nó em g_free_rcu. Dois callbacks pendentes não podem compartilhar o mesmo nó.

`cpu-address-space-retire.inc` usa uma pequena alocação com um nó RCU próprio
para liberar o armazenamento após o callback de destruição. O compositor
`stage_cpu_address_space.py` adapta somente essa chamada e mantém o aviso
LGPL original de physmem.c. A API pública e seus layouts permanecem iguais.

O probe chama a API real com a CPU parada e sem executar firmware. Intercepta
as submissões para verificar a identidade dos nós, retendo o lote inválido
da referência. Na candidata, entrega o lote seguro à RCU real e exige que a
destruição termine antes do callback de liberação. Resultado: **duas
submissões, zero duplicações e ambos os callbacks concluídos**, em nove checks.
A referência anterior registra duas submissões com uma duplicação, em sete
checks; isso é evidência do defeito observado, não aprovação de sua fila.

A primeira espera positiva do probe mantinha a BQL presa e falhou ao aguardar
os callbacks. Ela foi corrigida para drain_call_rcu, que solta a BQL. A falha
e a correção estão em `cpu-address-space-validation-observations.json`, com
o prefixo de data abaixo. O executável/fonte originais foram preservados em
dist-context-before-cpu-as; o fonte congelado também está em
`qemu-static/reference/cpu-address-space-before-drain.c`. O gate limita a
diferença entre probes à espera do ramo positivo.

O probe atual também foi ligado a uma recompilação do physmem.c anterior,
com os demais objetos atuais: esse controle de componente reproduz a
duplicação. Ele é identificado separadamente e não representa o produtor
antigo inteiro. O gate reexecuta o oráculo original preservado, a candidata
e esse controle, conferindo hashes, origem dos fontes e licença retida.

Aceites em `engine/integration/qemu-static/results/2026-12-19-cpu-address-space*`;
evidências em `engine/benchmarks/results/2026-12-19-cpu-address-space-*`.
Passaram o gate composto, 56 comparações de firmware, recargas/MMIO, seis
casos GDB, duas placas, QMP/I/O, contratos de memória/API/serialização,
12 execuções CPU/FP, 73 checks de lifecycle TCG e seus quatro controles,
além de 22 testes do motor. Inventário: **691 objetos, 690 fontes e 706
inclusões**, com **139 outputs, 113 compilados e 73 exclusões**.

Esta correção prepara a retirada dos espaços; não ativa o teardown completo
das CPUs. Ainda é necessário tratar o trabalho assíncrono pendente por CPU,
incluindo esperas síncronas que não podem ser descartadas. O probe cancela
apenas o trabalho de inicialização de sua máquina controlada e não prova
segurança de retirada com firmware ativo. Dispositivos, RAM, descarregamento,
revisão integral de licenças e velocidade efetiva até 3,00× continuam pendentes.

## Drenagem do trabalho na CPU antes da saída da fibra — 19/12/2026

`stage_cpu_work.py` compõe uma chamada a `lqemu_cpu_drain_work` antes de
desassociar a fibra de sua CPU. A implementação própria em
`cpu-work-drain.inc` usa o processador de fila existente, preservando os
avisos e as implementações LGPL originais. Pedidos síncronos usam itens na
pilha do chamador: descartá-los deixaria o chamador esperando indefinidamente.

O autoteste opcional `LASECSIMUL_LQEMU_CPU_WORK_SELFTEST=1` usa a fila real:
um callback assíncrono, um exclusivo, um pedido síncrono de outra thread e
um callback assíncrono enfileirado pelo primeiro. Verifica contexto da CPU,
BQL, exclusividade, ordem, retorno do chamador e fila observada vazia.
Nas sete instâncias com fibra criada, concluíram 28 callbacks e retornaram
sete chamadores síncronos. O gate confere também que as assertions estão
ativas no comando de compilação do objeto efetivamente ligado.

O lifecycle passou 88 checks com o autoteste e 81 no modo normal. O produtor
anterior passou 73 checks de compatibilidade com o mesmo harness; ele não
contém a injeção de tarefas e não reproduz uma falha de espera síncrona.
A instância que nunca criou uma fibra não é declarada drenada.

Aceites em `engine/integration/qemu-static/results/2026-12-19-cpu-work*`;
evidências em `engine/benchmarks/results/2026-12-19-cpu-work-*`.
O gate composto passou: 56 comparações de firmware, seis recargas/MMIO,
seis casos GDB, duas placas, QMP/I/O, contratos de memória e interfaces,
12 execuções CPU/FP e 22 testes do motor. Inventário: **691 objetos,
690 fontes, 708 inclusões; 142 outputs, 116 compilados e 73 exclusões**.
A auditoria mantém 258 revisões, 142 heranças, 57 gerados e seis expressões
pendentes; os novos arquivos próprios são GPL-3.0-or-later. Não há aprovação
integral de licenciamento ou distribuição.

Os produtores de trabalho ainda não estão fechados: controles, listeners e
outras threads podem enfileirar novas tarefas depois da drenagem. A fila de
inicialização de uma CPU nunca executada também exige tratamento próprio.
Esta etapa não autoriza retirar a CPU ou descarregar a DLL. O objetivo
continua sendo o LQEMU integrado ao Core, com encerramento completo e o
controle de velocidade do sistema inteiro em 1,00×, 1,50×, 2,00×, 2,50× e
3,00×; estes testes de encerramento não comprovam essas velocidades.

## Encerramento dos serviços de I/O antes da RCU — 19/12/2026

O caminho do Core retornava de qemu_main_loop sem executar qemu_cleanup:
isso ocorria tanto em vnext_b_main como no transporte legado de simuMain.
`stage_simul_cleanup.py` agora compõe a limpeza normal de QEMU nesses dois
caminhos, experimentalmente com `LASECSIMUL_LQEMU_IO_CLEANUP=1`. A chamada
ocorre após a saída da fibra, ainda com o transporte disponível, antes da
retirada de tabelas TCG e da drenagem/junção final da RCU. Não foi habilitada
por padrão nesta etapa.

No vNext-B, retira primeiro o callback de mudança de estado, a observação da
doorbell e os dois timers próprios de heartbeat/lockstep. Timers de periféricos
emprestados não são liberados por esse código. No legado, remove o timer de
sincronização e o hook de espera antes da limpeza e do unmap já existente.
Os avisos originais de simuliface.c são preservados; os dois includes próprios
são GPL-3.0-or-later. A composição de vnext_b.c reutiliza a transformação
de rastreamento RX de stage_clock, sem apagar o clock/rastreamento instalado.
Depois desta composição, não reaplicar stage_clock isoladamente sobre ela.

A primeira tentativa cobria somente o legado, enquanto o Core estava usando
vNext-B. O teste apontou a ausência do novo marcador. A integração vNext-B
inicial também expôs um estado válido de inicialização: o I/O pode retomar
runstate antes de o host executar a fibra, deixando stopped=false. O campo
created já é true nesse momento e não prova entrada na fibra. Após confirmar
o predicado de saída/quiescência e !running, a limpeza reconhece a parada
antes de vm_shutdown. A observação de falha foi preservada em
`2026-12-19-io-cleanup-initial-observation.json`; não é um aceite positivo.

O lifecycle atual passou **125 checks**, incluindo a instância sem fibra e
seis recargas; foram 118 sem injeção de trabalho CPU e 102 com a limpeza
desativada. O produtor anterior preservado passou 102 checks de compatibilidade.
Um teste externo adicional executou firmware real, conectou ao GDB e verificou
que a conexão aceita fechou e a porta foi liberada, reutilizando a mesma porta
nas seis recargas: **30 checks**. No produtor anterior e no modo desativado,
a conexão e o listener permanecem abertos, em cinco checks de cada controle.

No legado, seis cargas encerradas antes da primeira instrução passaram
**24 checks**, incluindo alocação/liberação da mesma porta GDB. A tentativa
de exigir PRONTO com firmware rodando no transporte legado não passou nem
na candidata nem no produtor anterior; os dois relatórios de observação
foram retidos. Não há aceite de execução normal de firmware nesse transporte.

Aceites em `engine/integration/qemu-static/results/2026-12-19-io-cleanup*`;
evidências em `engine/benchmarks/results/2026-12-19-io-cleanup-*`.
Passaram o gate composto, 56 comparações de firmware, seis recargas/MMIO,
seis casos GDB do controle funcional, duas placas, QMP/I/O, contratos de
memória/API/interfaces, 12 execuções CPU/FP e 22 testes do motor.
Inventário: **691 objetos, 690 fontes e 710 inclusões; 146 outputs,
120 compilados e 73 exclusões**.

Isso fecha serviços de I/O que podem produzir trabalho para CPU, mas não
prova o fechamento de todos os produtores. O desenho de encerramento ainda
precisa manter a CPU disponível para tarefas produzidas pela própria limpeza,
tratar a fila de uma CPU nunca executada e retirar espaços/objetos/dispositivos,
RAM e mapeamentos/handles do transporte. Não há autorização de FreeLibrary,
revisão integral de licenças ou aceite da velocidade efetiva de 1,00× a 3,00×.

## CPU disponível durante a limpeza de I/O — 19/12/2026

Parar a fibra antes de limpar I/O não permite concluir um pedido síncrono
produzido pela própria limpeza. O Core agora negocia o protocolo 2 pela função
opcional `lqemu_stop_protocol`. Ele só é ativado com
`LASECSIMUL_LQEMU_DRAIN_THROUGH_IO=1` e `LASECSIMUL_LQEMU_IO_CLEANUP=1`, em
DLL nativa Windows. Sem a função, sem o pré-requisito ou sem negociação pelo
host, permanece o protocolo anterior. A opção continua experimental.

A fibra para de executar firmware, reconhece a parada e passa a processar
somente a fila de callbacks da CPU. O Core continua retomando essa fibra na
mesma thread enquanto o I/O encerra seus serviços. Depois que a limpeza
retorna, a fibra faz a drenagem final, desassocia RCU/TLS/TCG e sinaliza sua
conclusão sob BQL. A thread de I/O espera esse sinal antes de retornar e antes
de o caminho legado desmontar seu mapeamento. A condição usada nessa espera
é destruída após o waiter recuperar a BQL, sem acesso posterior pela dona.

Uma carga nunca executada também ganha uma fibra somente para atender esses
callbacks, com o pedido de parada definido antes de sua entrada. O teste
observou **zero no tempo do Core antes e depois** desse encerramento. Cada
fibra retorna em sua própria thread nativa; a fibra criada apenas para parar
pode ter uma dona diferente da worker usada pelas cargas que executam firmware.

O autoteste opcional `LASECSIMUL_LQEMU_DRAIN_THROUGH_IO_SELFTEST=1` envia dois
pedidos reais de run_on_cpu a partir da thread de I/O: um antes e outro depois
de qemu_cleanup. Ambos usam estado na pilha do chamador e verificam conclusão
na CPU dona. Nas oito instâncias do lifecycle, retornaram **16 pedidos**.
O teste passou **107 checks** e outros **99** com essa injeção de I/O
desligada. A drenagem final de trabalho e sua injeção própria continuam
verificadas separadamente; não houve descarte de pedidos síncronos.

O teste Windows controlado bloqueia a limpeza de I/O depois de pedir trabalho
à dona. stop expira mantendo a instância viva, o callback é atendido e, após
liberar os eventos, uma nova tentativa conclui a fibra e a junção nativa/TLS.
O mesmo pedido é produzido com o componente Core anterior preservado:
ele registra requested=1, serviced=0 e é recusado pelo teste. O harness libera
os eventos antes de sair no controle negativo, evitando deixar o destrutor
TLS bloqueado durante o encerramento do processo Windows.

Foram testados Core antigo com DLL nova, DLL antiga com Core novo e o
pré-requisito de I/O ausente, com seis recargas em cada caso. Nenhum entra
indevidamente no novo protocolo. Seis recargas com conexão GDB real confirmam
fechamento e reutilização da mesma porta também no protocolo novo; os
controles anteriores continuam retendo o socket. No transporte legado,
seis cargas sem executar firmware passaram 24 checks com o novo protocolo,
incluindo callbacks antes/depois da limpeza e conclusão antes do unmap.

Aceites em `engine/integration/qemu-static/results/2026-12-19-stop-protocol*`;
evidências em `engine/benchmarks/results/2026-12-19-stop-protocol-*`.
Inventário: **691 objetos, 690 fontes e 713 inclusões; 149 outputs,
123 compilados e 73 exclusões**. As implementações da fila e os avisos
originais continuam preservados; as novas unidades e a interface são próprias,
GPL-3.0-or-later.

Ainda não há barreira de admissão para todos os produtores de trabalho.
A fila vazia observada no fim dos testes não autoriza liberar uma CPU diante
de produtores externos não encerrados. Retirada dos espaços/objetos de CPU,
dispositivos, RAM, mapeamentos/handles vNext-B, unload, adaptador completo
do motor e velocidades efetivas de 1,00× a 3,00× continuam pendentes.

O aceite composto passou com os mesmos EXE/DLL/Core medidos: 56 comparações
de firmware, seis recargas/MMIO com 109 checks, seis casos GDB funcionais,
duas placas, QMP/I/O, contratos de memória/API/interfaces, 12 execuções CPU/FP,
22 testes do motor e os dois testes específicos do Core. A regressão anterior
de junção nativa/TLS foi reexecutada contra seu componente preservado e passou.
A auditoria conserva 258 revisões, 142 heranças, 57 gerados e seis expressões
pendentes. Não há aprovação integral de licenças ou de distribuição.

## Retirada dos recursos Windows do transporte vNext-B — 19/12/2026

Além dos timers/serviços, a DLL ainda mantinha uma vista de memória, o handle
usado em OpenFileMapping e dois handles próprios de eventos. Eles são
independentes da vista e dos handles que o Core abre para os mesmos objetos.
`stage_vnext_release.py` passa a guardar explicitamente o handle de mapping;
`vnext-release.inc` retira a vista e fecha os três handles da DLL.

A opção experimental `LASECSIMUL_LQEMU_TRANSPORT_RELEASE=1` só pode liberar
esses recursos após a sincronização do protocolo 2 entre dona e I/O,
a junção efetiva da RCU e o encerramento do bridge MMIO. O chamador na DLL
exige resultado 1 da parada RCU. A implementação confirma também a conclusão
coordenada de I/O/CPU, remove referências globais ao mapping e limpa listas
de callbacks/timers emprestados sem liberar os objetos dos periféricos.
UnmapViewOfFile e CloseHandle têm seus resultados conferidos. Não há chamada
de FreeLibrary nesta etapa.

O Core oferece `LASECSIMUL_LQEMU_TRANSPORT_TRACE=1` para registrar os nomes
efetivos do mapping e dos eventos usados em cada partida, inclusive com a DLL
anterior. Isso permitiu um teste externo que usa OpenFileMapping/OpenEvent
do Windows, sem manter handles de observação abertos durante a parada.
Primeiro exige que os três objetos existam; depois de stopMcuFirmware retornar,
exige que o Windows responda ERROR_FILE_NOT_FOUND para todos eles. O Core
continua ativo e responde a IPC após cada consulta.

Foram sete instâncias por caso: carga inicial sem executar firmware e seis
recargas reais. Com liberação habilitada e no modo sem injeção de repetição,
passaram **56 checks em cada caso**: ao todo, **14 vistas e 42 handles próprios
retirados**, com 42 objetos de kernel ausentes após a parada. O autoteste
`LASECSIMUL_LQEMU_TRANSPORT_RELEASE_SELFTEST=1` repete o helper de retirada e
observa zero vistas/handles na segunda chamada.

Usando o mesmo Core atual, a DLL anterior preservada conserva os três objetos
após a parada. Também os conservam os controles com a liberação desligada,
sem RCU, sem protocolo coordenado e sem limpeza de I/O: **35 instâncias e
42 checks em cada um dos cinco controles**. Ausência do objeto não é inferida
apenas de logs; um erro de acesso diferente de ERROR_FILE_NOT_FOUND faz o
probe falhar.

Os relatórios do kernel usam o prefixo `transport-release-kernel-`, separado
dos contratos de TCG/lifecycle. Uma colisão inicial de nomes normal/off foi
identificada, a coleta de objetos foi repetida nesse prefixo e o gate confere
os hashes e os nomes de todos os relatórios selecionados. A coleta preliminar
que apontava para arquivos sobrescritos não integra o aceite.

Aceites em `engine/integration/qemu-static/results/2026-12-19-transport-release*`;
evidências em `engine/benchmarks/results/2026-12-19-transport-release-*`.
Passaram o gate composto, 56 comparações de firmware, seis recargas/MMIO,
seis casos GDB, duas placas, contratos anteriores de memória/API/interfaces,
12 execuções CPU/FP, os contratos de protocolo/I/O e os 22 testes do motor.
Os dois testes específicos do Core e a regressão de junção nativa/TLS também
passaram. Inventário: **691 objetos, 690 fontes e 715 inclusões; 151 outputs,
125 compilados e 73 exclusões**. As novas unidades/interface são próprias,
GPL-3.0-or-later; os avisos originais foram preservados.

Esta entrega cobre encerramento normal da DLL Windows. Não comprova limpeza
de todos os caminhos de falha de inicialização ou do transporte Linux.
Objetos de CPU, dispositivos, RAM e outros metadados ainda permanecem; também
faltam o fechamento de todos os produtores, unload, adaptador completo do
motor, revisão integral de licenças e aceite da velocidade efetiva de
1,00×, 1,50×, 2,00×, 2,50× e 3,00×.

## Retirada dos espaços de endereço da CPU — 19/12/2026

Com `LASECSIMUL_LQEMU_CPU_AS_RELEASE=1`, o encerramento coordenado agora
retira os espaços da CPU no perfil STM32F405 validado. Exige protocolo 2,
IO_CLEANUP, RCU_STOP, TCG_RELEASE e CPU_TCG_RELEASE. A opção permanece
experimental; não libera o objeto CPU nem a RAM.

O backend físico é mantido com seu aviso original. Uma interface privada de
hooks é instalada por cpu_address_space_init; o compositor acrescenta
`cpu-address-space-exit.inc` no mesmo contexto que conhece CPUAddressSpace.
Isso evita expor o layout privado ao Core ou alterar a API pública de memória.
Um backend sem esses hooks não pode efetuar a nova retirada. O componente
físico histórico dos probes continua compilado a partir de seus bytes antigos,
sem acrescentar implementações fictícias para os hooks.

A sequência precisa considerar que memory_listener_unregister pode chamar
commit, que enfileira tcg_commit_cpu com um ponteiro para CPUAddressSpace.
Por isso ela valida primeiro todos os arrays completos e CPUs paradas, remove
todos os listeners, depois envia uma barreira run_on_cpu para cada dona.
O callback verifica que os slots ainda vivem, que os listeners estão retirados
e que os dispatches estão atualizados. Só após essas barreiras são chamados
cpu_address_space_destroy e a liberação original dos arrays. Slots já
parcialmente destruídos são recusados antes de qualquer alteração.

A retirada ocorre após qemu_cleanup e o segundo pedido de I/O, mas antes da
drenagem final/saída da dona e da junção RCU. O helper de armazenamento já
existente mantém seu nó RCU separado e agora conta as liberações realmente
executadas nessa retirada. Após a junção, o relatório exige callbacks completos,
arrays nulos e aliases cpu->as nulos, antes de encerrar MMIO e transporte.

Na sequência principal de oito instâncias, passaram **107 checks**: havia
trabalho pendente antes de cada uma das oito barreiras, os oito callbacks de
armazenamento concluíram, oito arrays foram liberados e os aliases ficaram
nulos. A carga inicial não executou firmware e o tempo do Core permaneceu
zero. No modo desligado, oito instâncias conservaram seus slots/arrays/aliases,
também em 107 checks. A DLL anterior passou 107 checks como controle de
compatibilidade; não é apresentada como reprodução de um defeito de liberação.

Cinco controles retiraram, separadamente, RCU, cache TCG, recursos TCG da CPU,
protocolo coordenado ou limpeza de I/O: **35 instâncias, 49 checks por caso**.
O diagnóstico `LASECSIMUL_LQEMU_CPU_AS_TRACE=1` permite observar slots ainda
vivos quando a retirada não ocorre. Sem RCU, exige-se a mensagem de recusa.
O fixture de transporte ganhou --expect-log para aguardar essas observações,
em vez de aceitar ausência de mensagens por atraso do leitor de logs.

Aceites em `engine/integration/qemu-static/results/2026-12-19-cpu-as-exit*`;
evidências em `engine/benchmarks/results/2026-12-19-cpu-as-exit-*`.
O gate composto passou com os mesmos binários medidos: 56 comparações de
firmware, seis recargas/MMIO, seis casos GDB, duas placas, QMP/I/O, contratos
de memória/API/interfaces, 12 execuções CPU/FP e 22 testes do motor. Foram
reexecutados os contratos nativos de parada/TLS, o oráculo histórico da dupla
submissão RCU e seu controle de componente. O Core permaneceu byte idêntico
ao da etapa anterior. Inventário: **691 objetos, 690 fontes e 717 inclusões;
153 outputs, 127 compilados e 73 exclusões**. As novas unidades/interface
são próprias, GPL-3.0-or-later; a auditoria conserva as revisões pendentes.

Esta sequência fecha a publicação dos commits desses listeners no perfil
validado. Não constitui barreira geral contra todos os produtores nem aceite
de hot-unplug genérico, arrays parcialmente destruídos ou falhas de startup.
Objetos CPU, dispositivos, RAM, outros metadados, unload, revisão integral de
licenças, adaptação completa do motor e velocidade efetiva até 3,00× continuam
pendentes.

## Retirada experimental dos registros da CPU — trabalho em validação

`LASECSIMUL_LQEMU_CPU_UNREALIZE=1` acrescenta a retirada dos registros da
CPU após o flush e a retirada TCG, antes da junção RCU. Exige conclusão
coordenada de I/O/dona, espaços de endereço já retirados, fila vazia, CPU
parada e pai/reset ARMv7M presentes. A opção permanece desligada por padrão.

A implementação usa qdev_unrealize para retirar VMState e a entrada na lista
global de CPUs, remove o reset ARMv7M e libera o array de registros GDB.
Mantém uma referência temporária até a RCU terminar, conferindo depois o
estado unrealized, ausência de registros e preservação do mesmo pai QOM.
O objeto CPU não é liberado: ARMv7M e periféricos ainda guardam referências.

O teste `test_cpu_unrealize.py` confere a ordem TCG → unrealize → RCU →
relatório final, incluindo a carga que nunca executou firmware e recargas.
Controles desligam separadamente a opção, retirada AS, RCU, TCG, recursos
TCG da CPU, protocolo ou I/O. CPU_UNREALIZE_TRACE=1 observa os registros
retidos diretamente nas listas de reset, VMState e CPU/GDB. O produtor
anterior é controle de compatibilidade, não reprodução de uma falha.

Esta etapa ainda está em validação; não constitui aceite consolidado nem
conclusão do encerramento integral. RAM, dispositivos, alocações privadas
ARM, objeto CPU, unload e velocidade efetiva até 3,00× continuam pendentes.

Checkpoint verificado: `results/2026-12-19-cpu-unrealize-registrations.json`
em qemu-static vincula os produtores preservados, fontes, avisos, includes
compilados e assertions ativas aos nove casos reais. O caso principal retira
oito registros de reset, 16 entradas VMState e oito arrays GDB em oito
instâncias. Passaram também 56 comparações de firmware, contratos de memória
e interfaces, recargas/MMIO, duas placas, 22 testes do motor e os dois testes
específicos do Core. A recomposição --check confirmou os 160 outputs instalados.
Ainda falta integrar este verificador ao aceite composto e atualizar a auditoria
consolidada; este checkpoint não substitui esses passos.

Continuação do aceite composto: o verificador foi integrado, mas o aceite
permanece pendente. O probe histórico CPU-AS falhou com acesso inválido.
O backtrace registra tcg_commit_cpu → process_queued_cpu_work na thread
MTTCG, acessando CPUAddressSpace após sua liberação pelo probe. A fila
inicial descartada pelo harness não cobre o último commit produzido por
memory_listener_unregister. A sequência de encerramento coordenado possui
uma barreira para esse caso; isso não corrige automaticamente o probe isolado.
A observação e o backtrace estão em
`engine/benchmarks/results/2026-12-19-cpu-unrealize-cpu-as-observation.json`.
É necessário corrigir a propriedade/atendimento da fila no harness e validar
essa mudança com o produtor anterior; não remover a verificação nem tratar
essa execução como aceite positivo. A auditoria consolidada continua pendente.

Correção do harness CPU-AS: o trabalho inicial passou a ser atendido com
run_on_cpu, sem descarte da fila. Um wrapper de memory_listener_unregister
chama a implementação real e envia outra barreira run_on_cpu antes de
retornar ao destrutor, enquanto CPUAddressSpace ainda existe. As duas
barreiras verificam a thread dona e a CPU parada. O teste de identidade dos
nós RCU e as verificações de callbacks permanecem preservados.

A candidata passou 12 checks, duas submissões distintas e ambos os callbacks
RCU concluídos; o backend físico antigo, recompilado com os demais objetos
atuais, passou 10 checks e reproduziu uma dupla submissão, retida pelo probe.
Ambos completaram as duas barreiras reais. O fonte anterior do harness foi
congelado em `reference/cpu-address-space-before-owner-barrier.c`; o gate
confere que a diferença se limita ao atendimento da dona. O executável
histórico inseguro e seu resultado continuam conferidos por hash, mas não
são reexecutados. `cpuAddressSpaceFrozenOracleReplayed` passa explicitamente
a false; a reprodução atual usa o controle de componente corrigido.

Aceite composto concluído após a correção do harness e a atualização da
contagem da interface de parada: a unidade CPU unrealize é seu quinto
consumidor, conferido pela fonte própria e pelo inventário. Resultados em
`engine/integration/qemu-static/results/2026-12-19-cpu-unrealize.json` e
`2026-12-19-cpu-unrealize-notice-audit.json`. A produção permaneceu com os
mesmos EXE/DLL/Core já medidos; somente os executáveis dos probes foram
religados para corrigir o atendimento da fila.

Passaram os nove casos de registros CPU, contratos históricos de CPU-AS/RCU,
TCG/protocolo/I/O, recursos Windows, memória/API/interfaces, 56 comparações
de firmware, seis recargas MMIO, seis casos GDB, duas placas, 12 execuções
CPU/FP, 22 testes do motor e dois testes específicos do Core. A regressão de
junção nativa/TLS também foi reexecutada. Inventário: **691 objetos, 690 fontes,
722 inclusões; 160 outputs, 134 compilados e 73 exclusões**. A auditoria
mantém 258 revisões, 142 heranças, 57 gerados e seis expressões pendentes.
O aceite continua restrito ao perfil experimental; CPUState e suas alocações
ARM, dispositivos, RAM, unload e velocidades efetivas até 3,00× não estão
concluídos.

### 19/12/2026 — Seletor de velocidade e medição na extensão

Implementado o comando `lasecsimul.selectSimulationSpeed`, também acessível
pela barra de status, com **1,00× (padrão), 1,50×, 2,00×, 2,50× e 3,00×**.
A seleção grava `lasecsimul.simulation.realTimeRate`, configuração já enviada
ao Core. O valor escolhido persiste no workspace (ou globalmente sem workspace);
valores personalizados e zero/ilimitado continuam disponíveis nas configurações.
O fator controla o ritmo solicitado, sem alterar os Hz nominais dos dispositivos.

A barra mostra solicitação, taxa medida do circuito e taxa medida do primeiro
MCU informado pela telemetria, separadamente. Usa `performance.now()` e uma
janela superior a um segundo, sem timer ou IPC adicional. Reinício, pausa/parada,
desconexão e mudança de fator descartam as leituras anteriores. Reinício apenas
do MCU descarta imediatamente sua taxa sem apagar a do circuito; taxa medida
zero aparece como 0,00×, nunca como ilimitada.

Validação: compilação TypeScript da extensão, webview e labembed; compilação
dos testes; 13 casos de `coreLifecycle.test.js`; teste do controlador compilado
com API VS Code simulada cobrindo os cinco fatores, cancelamento, limpeza e
exibição de circuito 3,00× com MCU 1,00×. Não foi realizado teste visual em um
Extension Host nem benchmark do sistema completo nesta alteração.

O aceite da aceleração integral permanece pendente: o modo legado de tempo
real do MCU ainda admite dilatação de instruções sob carga. Selecionar 3,00×
não comprova MCU, áudio, DMA e periféricos a 3,00× nem precisão de ciclos.
Esta entrega não conclui teardown completo, auditoria de licenças, adaptador
CPU, descritores/periféricos ou a segunda MCU das etapas seguintes.

### 19/12/2026 — Medição integrada dos cinco fatores no Core

Adicionado `engine/benchmarks/lib/stm32-system-speed.mjs`: inicia o Core com
LQEMU em fiber, exige `LASECSIMUL_ESP32_TIMING=exact`, carrega o firmware
pausado em tempo zero e troca os cinco fatores na mesma instância em execução.
Cada fator tem um segundo de aquecimento, cerca de três segundos de medição
e uma pausa de 300 ms que deve preservar os relógios do circuito e do MCU.
O JSON conserva todas as amostras, latências IPC, hashes dos cinco artefatos,
ambiente experimental e log do Core. A medição usa o ponto médio de cada
pedido IPC no relógio monotônico do Node; o relógio MCU vem da telemetria
do primeiro MCU, não é inferido do avanço do Scheduler.

Resultados de uma execução por carga (diagnóstico, não mediana comparativa):

| Solicitação | Ocioso: circuito / MCU | IRQ 100 kHz: circuito / MCU |
|---|---|---|
| 1,00× | 1,0003 / 0,9997× | 0,9999 / 1,0003× |
| 1,50× | 1,4996 / 1,4997× | 1,4991 / 1,4986× |
| 2,00× | 2,0006 / 2,0002× | 1,9598 / 1,9598× |
| 2,50× | 2,4999 / 2,4991× | 2,0157 / 2,0157× |
| 3,00× | 2,9998 / 3,0000× | 1,8941 / 1,8941× |

Os invariantes de coleta, monotonicidade, firmware no tempo zero, fiber real
e pausa passaram nas duas cargas. Com tolerância de 5%, a carga ociosa atingiu
os cinco fatores; IRQ 100 kHz não atingiu 2,50× e 3,00×. `passed` do relatório
indica validade da coleta; `measuredFiveFactorsWithinTolerance` registra a
capacidade separadamente e é **false** para IRQ 100 kHz. Não há justificativa
para anunciar 3× nessa carga. O modo `exact` evita a dilatação legada, mas ainda
conta um ciclo por instrução: esta prova não confere ciclos físicos do Cortex-M4.

Evidências: `engine/benchmarks/results/2026-12-19-system-speed-idle.json` e
`2026-12-19-system-speed-irq100k.json`. Core, QEMU EXE e DLL têm os mesmos
hashes do aceite CPU-unrealize anterior; não houve nova promoção de binários.
O aceite integral permanece pendente: comparação de timestamps e ordem dos
eventos entre fatores, retomada sem salto, placas comunicando, áudio e DMA,
rodadas repetidas e análise de desempenho insuficiente em cargas maiores.

### 19/12/2026 — Padrão sem dilatação de instruções

O limite medido em IRQ 100 kHz evidencia por que a velocidade solicitada não
pode ser implementada esticando instruções. Alterado o padrão do Core VNEXT-B
e da extensão para `exact`: ausências e valores inválidos desabilitam a
dilatação; somente `LASECSIMUL_ESP32_TIMING=realtime` ou a seleção explícita
correspondente nas configurações habilita o comportamento legado. Configurações
`realtime` já salvas são preservadas, com descrição explícita da limitação.
O nome histórico `esp32Timing` continua por compatibilidade, mas a configuração
também alcança STM32 contado por instrução. A migração do antigo `mttcg` agora
aponta para `exact`. A mudança exige reiniciar o Core.

O diagnóstico de lançamento informa a política selecionada. O setter continua
publicando `lockstep_realtime=0` antes de ativar o guest no modo padrão;
`mcu_controller_real_qemu` passa a conferir esse campo na página compartilhada,
enquanto `mcu_debug_launch` cobre ausência, `exact`, valor inválido e opt-in
`realtime`. O coletor integrado aceita `--timing default` com a variável ausente,
exige o diagnóstico sem dilatação e registra seu próprio hash e data de coleta.

O termo `exact` ainda significa um ciclo por instrução; não é precisão física
de cada instrução do Cortex-M4/ESP32. O modo legado não satisfaz o requisito de
aceleração sem alterar a temporização. A fila própria permanece sem adaptador
TCG e sem substituição dos timers antigos: esta alteração corrige a política
de ritmo, não conclui as etapas 4/6 nem o aceite integral até 3×.

Validação desta política: Core Release e extensão/webview/labembed recompilados;
`mcu_debug_launch` aprovado; quatro execuções do teste com ESP32/QEMU real
confirmaram lockstep e o bit de dilatação esperado, inclusive com valor inválido.
Evidência em `engine/integration/qemu-static/results/2026-12-19-default-timing-policy.json`;
o coletor `test_timing_policy.py` rejeita skips e exige a observação da página real.

Sem `LASECSIMUL_ESP32_TIMING`, o novo Core também completou os cinco fatores e
pausas no coletor integrado com STM32/LQEMU em fiber. Na carga ociosa, 3×
solicitados produziram circuito **3,0012×** e MCU **3,0025×**, dentro da tolerância
de 5%. Na carga IRQ 100 kHz, as solicitações 2×/2,5×/3× produziram aproximadamente
**1,7462×/1,9173×/1,7904×**, com ambos os relógios avançando juntos abaixo do
pedido. Os cinco fatores passaram os invariantes de pausa e monotonicidade nas
duas cargas; o critério de taxa é false na segunda. São diagnósticos de uma
execução por carga, não comparação de desempenho entre commits.
Resultados em `engine/benchmarks/results/2026-12-19-default-speed-idle.json` e
`2026-12-19-default-speed-irq100k.json`. O hash do Core mudou por esta correção;
os resultados históricos anteriores permanecem associados ao produtor antigo.
Nenhum EXE/DLL distribuído foi promovido, nem o aceite composto completo foi
declarado novamente com esse novo Core.
Também passaram o teste do seletor compilado, `qemu_process_manager` e
`mcu_usart_monitor`; este último foi recompilado com o novo controlador antes
da execução final.

### 19/12/2026 — Liberação experimental das tabelas MPU da CPU retirada

Acrescentada a opção **`LASECSIMUL_LQEMU_ARM_MPU_RELEASE=1`**, desligada por
padrão. Após retirada dos registros CPU, parada coordenada da dona/I/O e
conclusão real do RCU, libera `pmsav7.drbar`, `drsr` e `dracr` e limpa seus
ponteiros. No Cortex-M4 medido são três arrays de oito palavras: **96 bytes
por instância**. A CPU permanece permanentemente retirada; o recurso não
implementa hot-unplug nem reutilização da mesma CPU.

[C] O preflight examina todas as candidatas antes de liberar a primeira.
Recusa perfis fora de M-profile/PMSAv7, V8, número de regiões inválido e
conjuntos parcialmente presentes. A chamada de liberação exige BQL, CPU
parada/não realizada, AS e tabelas TCG ausentes e fila de trabalho vazia.
O chamador exige também a lista de CPUs já retiradas e o resultado positivo
da conclusão RCU. Não libera CPUState, CP registers, listas de depuração,
dispositivos, NVIC, RAM ou referências do QOM/GDB. O comportamento de outros
modelos ARM não foi validado por esta campanha.

[M] `test_arm_mpu_exit.py` aprovou dez variantes e 73 instâncias ao todo:
liberação ativada, produtor anterior congelado, opção desligada e ausência
individual de CPU-unrealize/CPU-AS/RCU/code-cache/CPU-TCG/protocolo/I/O.
Com a opção ligada, oito instâncias liberaram **768 bytes** após RCU,
incluindo a instância sem execução inicial, seis recargas e a parada final
pausada. O selftest repetiu a liberação das tabelas já nulas. Os controles da
candidata observaram as tabelas ainda presentes (96 bytes) e nenhuma liberação.
O produtor antigo foi reexecutado para compatibilidade; sua instrumentação
não observa os ponteiros MPU, explicitado por `historicalMpuPointerStateObserved=false`.

O verificador confere hashes de EXE/DLL/Core, fontes e units compiladas,
reversão exata das alterações de fronteira, assertions habilitadas e ordem
RCU → liberação MPU → conclusão dos registros CPU. A interface privada passa
a sete consumidores, somente após conferir a nova unit ARM por hash e contagem.
Integrado ao gate composto por `--arm-mpu-contracts`, `--arm-mpu-reference-dir`
e `--arm-mpu-reference-acceptance`.

EXE/DLL recompilados; composição `--check` e os 22 testes do motor aprovados.
Inventário local `engine/build/audit/p5-arm-mpu-inventory.json`: **691 objetos,
690 fontes, 724 inclusões; 162 outputs e 73 exclusões**, sem entradas mais novas
que os objetos. Auditoria de notices: 951 sem atenção adicional, 258 revisões,
142 heranças, 57 gerados e seis expressões; não é aprovação jurídica/distributiva.
Evidências do componente em `engine/integration/qemu-static/results/2026-12-19-arm-mpu-component.json`,
auditoria correspondente e `engine/benchmarks/results/2026-12-19-arm-mpu-*.json`.

Os testes do componente não substituem a campanha diferencial completa,
GDB/MMIO, duas placas, API/memória/interfaces e os contratos históricos.
O aceite composto posterior está registrado a seguir. Nenhum binário
distribuído foi promovido. Teardown integral, adaptador CPU, fila de eventos
integrada e demais etapas, incluindo velocidade integral até 3×, continuam abertos.

### 19/12/2026 — Aceite composto do produtor com liberação MPU

Concluídas as 15 fases da campanha, com código de saída zero em todas.
Resultados finais em `engine/integration/qemu-static/results/2026-12-19-arm-mpu-full.json`,
`2026-12-19-arm-mpu-full-runtime.json` e auditoria de notices correspondente.
Os relatórios por caso usam o prefixo `engine/benchmarks/results/2026-12-19-arm-mpu-full-`;
as evidências das fases anteriores foram preservadas.

[M] O diferencial passou nas **56 execuções** (sete rodadas alternadas dos
quatro casos, incluindo duas placas), sem instabilidade da referência e com
igualdade das linhas/timestamps observados. Passaram também seis casos GDB,
seis recargas MMIO, o autoteste com duas placas, 12 execuções CPU/FPU,
175.862 verificações de memória/76 snapshots, 853 verificações da API de
memória e 2.138.451 de interfaces. Mantidos os digests históricos dos contratos.

Foram reexecutados controles de CPU-AS/RCU, TCG, filas da dona, parada
coordenada com I/O, sockets, transporte Windows, retirada de registros CPU,
componentes Core/DLL anteriores, timeout/retry e junção nativa/TLS.
Passaram os 22 testes do motor e os dois testes específicos do Core
(`qemu_process_manager` e `mcu_usart_monitor`). Os seis casos GDB cobrem
monitor HMP ausente, MPU, instrução indefinida, DBGMCU, armazenamento e bit-band.

O gate composto inclui `--arm-mpu-contracts` e confirmou oito liberações
de tabelas, **768 bytes**, assertions habilitadas e CPUState retido.
Essa evidência de componente foi reutilizada somente após conferir os mesmos
hashes de EXE/DLL/Core/inventário; as demais campanhas acima foram coletadas
novamente. EXE `c20aa14a…`, DLL `8e1a7f7f…`, Core `d6c82feb…`.
O caminho próprio de memória e os gates de CPU/AS/RCU foram habilitados na
campanha MMIO/duas placas; a opção de liberação MPU permanece desligada por
padrão no produto.

Inventário: **162 outputs, 136 compilados, 73 exclusões; 691 objetos,
690 fontes, 724 inclusões**, sem inputs mais recentes que seus objetos.
A auditoria mantém 258 revisões, 142 heranças, 57 gerados e seis expressões
pendentes; 951 entradas não pedem atenção adicional pelo classificador.
O resultado é aceite de regressão do perfil experimental existente, não
conclusão do LQEMU nem aprovação de distribuição/licenças.

Continuam pendentes CPUState e outras alocações privadas, listas de depuração,
referências GDB/QOM/NVIC, dispositivos/RAM, fechamento de todos os produtores
de trabalho, unload, falhas de inicialização e outros hospedeiros. Este aceite
também não substitui as etapas de adaptador CPU, descritores, eventos/sinais,
DMA, segunda MCU ou precisão/velocidade integral de 1× a 3×.

### 19/12/2026 — Retirada experimental das listas de depuração na dona

Adicionada **`LASECSIMUL_LQEMU_CPU_DEBUG_RELEASE=1`**, desligada por padrão.
A thread dona remove breakpoints/watchpoints pelas APIs originais depois
da limpeza coordenada de I/O e do drain de trabalho, antes de destacar a
dona e antes de liberar TLB/TCG. Watchpoints ainda invalidam entradas TLB
durante a remoção; tentar removê-los depois da liberação dessas tabelas não
é um caminho admitido. A parada negociada precisa estar estacionada, com
I/O concluído e dona ainda não destacada.

O preflight admite o caminho M-profile anterior a V8. Antes de liberar os
nós, limpa os aliases ARM `cpu_breakpoint[]`/`cpu_watchpoint[]` e o ponteiro
`watchpoint_hit`. Usa remoção por referência em cada nó, inclusive nós sem
os bits BP_GDB/BP_CPU, em vez de depender de uma máscara que os ignorasse.
Confere CPU não executando, BQL/dona corretos, cache TCG ainda vivo e fila
vazia. Não libera CPUState, registros numéricos de debug, GDBState, NVIC,
dispositivos, RAM ou módulo; não permite reutilizar essa CPU retirada.

[M] `stm32-debug-exit.mjs` fez conexões RSP reais e instalou `Z0` e `Z2`,
deixando um breakpoint e um watchpoint do GDB presentes até a parada.
Passaram **seis variantes, seis recargas cada: 36 conexões**. Os modos foram
liberação com selftest, normal, produtor anterior, opção desligada, protocolo
desligado e I/O cleanup desligado. O controle sem I/O usa portas distintas,
pois a retenção do listener é esperada nesse controle.
As recargas alternam parada pausada e parada após `continue` do GDB, com
avanço do relógio MCU verificado. Os pontos ficam em endereços não usados
pelo laço ocioso, para não interrompê-lo durante essa verificação.

No modo normal, as seis recargas liberaram 12 nós instalados pelo GDB e
observaram listas vazias. O selftest acrescenta três pontos de cada tipo
pelas APIs originais, incluindo BP_CPU e pontos sem bits de proprietário;
vincula dois deles aos aliases ARM e cria um `watchpoint_hit` sintético.
Foram 48 nós removidos nesse modo (incluindo os do GDB) e 12 aliases limpos,
com repetição da limpeza retornando zero. Não é prova de um watchpoint
disparado por acesso real do guest. Nos controles da candidata, o inspetor
observou o breakpoint/watchpoint GDB ainda presentes e nenhuma liberação.
O produtor anterior foi reexecutado para compatibilidade; não tem o novo
inspetor, registrado por `historicalDebugPointerStateObserved=false`.
Uma campanha adicional cobriu quatro estados da dona: retirada inicial sem
executar firmware, duas recargas e a parada final pausada. O relógio inicial
permaneceu em zero; cada estado removeu os seis nós do selftest e os dois
aliases, com repetição segura. Evidência em `2026-12-19-cpu-debug-owner-paths.json`.

O verificador liga os resultados aos hashes de Core/EXE/DLL, às quatro
unidades/interfaces próprias compiladas e à ordem I/O → drain → debug →
destacamento → observação → liberação TCG. Confere assertions na unidade
comum e na ARM e reversão exata das fronteiras alteradas. O cabeçalho privado
tem quatro consumidores. O fonte ARM anterior foi reconstruído pela reversão
exata do glue novo e conferido com o hash do inventário já aceito; os demais
fontes e os binários foram congelados antes da alteração.

EXE/DLL recompilados, composição `--check`, seis variantes GDB, quatro estados
adicionais da dona e 22 testes
do motor aprovados. Inventário local `engine/build/audit/p5-cpu-debug-inventory.json`:
**166 outputs, 73 exclusões; 691 objetos, 690 fontes e 728 inclusões**, sem
inputs mais recentes que seus objetos. Auditoria: 955 entradas sem atenção
adicional, 258 revisões, 142 heranças, 57 gerados e seis expressões pendentes.
Isso não é aprovação jurídica/distributiva.

Evidência em `engine/integration/qemu-static/results/2026-12-19-cpu-debug-component.json`,
auditoria correspondente e `engine/benchmarks/results/2026-12-19-cpu-debug-*.json`.
O gate composto aceita `--cpu-debug-contracts`, `--cpu-debug-reference-dir`
e `--cpu-debug-reference-acceptance`. A projeção do gate MPU reconhece o
glue novo apenas após conferir seus hashes/consumidores; o controle
`2026-12-19-cpu-debug-mpu-projection-control.json` aprovou a reversão e
rejeitou a reutilização dos relatórios MPU do produtor antigo.

O aceite de componente não declara os 56 diferenciais nem todos os contratos
históricos para esses novos bytes. O aceite composto posterior está registrado
ao final deste documento. Nenhum binário distribuído foi promovido. CPUState e outras
alocações, referências globais GDB/QOM/NVIC, dispositivos/RAM, fechamento de
produtores e unload seguem pendentes, assim como as demais etapas do motor
e o aceite integral dos fatores de velocidade até 3×.

### 19/12/2026 — Observação de EOF e prontidão nas recargas GDB

A campanha composta do produtor de debug parou no teste de sockets: o
cliente não observou `close` na quarta recarga. O relatório original,
seu hash de fixture e texto fonte foram preservados em
`engine/benchmarks/results/2026-12-19-cpu-debug-socket-observation.json`;
o estado da campanha interrompida também foi guardado. Não foi promovido
um aceite sobre essa falha.

Dois problemas do harness foram corrigidos. O cliente anterior não consumia
dados do GDB: um pacote final podia manter EOF atrás do buffer legível e
impedir a emissão de `close`. Um controle TCP independente reproduziu isso;
num probe RSP com QEMU real, o listener foi liberado com 18 bytes ainda
pendentes no cliente, e o fechamento apareceu depois da drenagem. Esse
probe falho do observador anterior está preservado em
`2026-12-19-cpu-debug-socket-rsp-eof-observation.json`. Dois replays sem a
consulta adicional (6 e 12 recargas) passaram; a causa específica da falha
original, sem snapshot do buffer, permanece não comprovada.

Além disso, o harness chamava `loadMcuFirmware` diretamente e conservava
`board.text`: o `[PRONTO]` anterior podia satisfazer a espera da recarga
seguinte. Agora limpa o texto a cada carregamento, exige resposta à consulta
RSP e conexão aberta antes da parada. O observador próprio consome os bytes
sem destruir o socket nem fabricar EOF. Permanecem as exigências de evento
real de fechamento em até dois segundos e liberação da mesma porta; os
controles anterior/sem cleanup precisam continuar retendo a conexão/porta.

`socket_close_observer_test.mjs` aprovou quatro casos TCP reais: observador
anterior com pacote final, observador drenado com pacote final, peer ainda
aberto e EOF sem pacote. O controle negativo prova que receber dados não
vira fechamento artificial. Resultado em `2026-12-19-socket-close-observer.json`.
O gate I/O agora exige `--io-cleanup-observer-control`, confere os hashes
desse teste/helper e vincula a observação de cada conexão ao mesmo helper.

O replay reforçado aprovou 42 verificações/6 recargas da candidata, sete
verificações em cada controle de retenção e os dois grupos legados de 24.
Nenhum byte de Core/EXE/DLL foi alterado nesta correção. A campanha foi
retomada do gate de sockets com a falha anterior preservada, mantendo as
cinco fases bem-sucedidas cujos produtores e fixtures não mudaram. A conclusão
composta posterior está registrada a seguir.

Para interpretar a contagem solicitada pelo usuário: o inventário auditado
do perfil tem **1.418 entradas de fontes/inclusões**; 955 estão classificadas
sem atenção adicional e 463 em revisão/herança/geração/expressões. Isso é
classificação da auditoria, não número de bibliotecas reescritas nem percentual
de conclusão do LQEMU inteiro.

### 19/12/2026 — Aceite composto do produtor com retirada de debug

Concluídas **16 fases bem-sucedidas** da campanha, preservando separadamente
a tentativa interrompida do observador de sockets. A retomada repetiu o gate
de sockets com o observador corrigido e manteve as cinco fases anteriores
somente porque seus produtores e fixtures não mudaram. A causa específica
da falha inicial continua não comprovada; o aceite não afirma uma correção
de sockets no QEMU. Os controles de EOF e prontidão acrescentam evidência,
sem remover a exigência de fechamento real, retenção nos controles negativos
ou reutilização da porta.

O resultado está em `engine/integration/qemu-static/results/2026-12-19-cpu-debug-full.json`,
com runtime e auditoria correspondentes. O arquivo
`engine/benchmarks/results/2026-12-19-cpu-debug-full-campaign.json` guarda
comandos, fontes/hashes dos drivers locais, as fases concluídas e a tentativa
falha anterior. Os resultados anteriores permanecem preservados.

[M] Passaram **56 execuções diferenciais**, sem instabilidade da referência,
seis casos GDB, seis recargas MMIO, duas placas, 12 execuções CPU/FPU,
175.862 verificações de memória/76 snapshots, 853 da API e 2.138.451 de
interfaces, com os digests históricos. Também passaram os controles de
CPU-AS/RCU, TCG, trabalho na dona, protocolo/I/O, sockets, objetos Windows,
registros CPU, interoperação de versões e timeout/retry/junção nativa/TLS.
Os 22 testes do motor e os dois testes específicos do Core passaram.

O gate I/O vinculou os quatro controles TCP ao helper de drenagem por hash.
As seis conexões reais da candidata receberam resposta GDB antes da parada,
fecharam e liberaram a mesma porta; os controles desligado/anterior mantiveram
conexão/porta. O gate de debug vinculou **36 conexões GDB e quatro estados da
dona**, incluindo retirada sem executar firmware, ao mesmo EXE/DLL/Core.
Foram conferidos os 12 nós GDB removidos no normal, 48 nós no modo selftest,
os aliases ARM e a ordem antes de liberar a TLB. Essa evidência foi reutilizada
somente após conferir identidade dos produtores e fixtures.

A campanha MPU de dez variantes foi **recoletada para os novos binários**.
Passou a projeção estrita do glue ARM de debug, com oito liberações de tabelas
MPU (768 bytes) e CPUState ainda retido. EXE `af931337…`, DLL `db7c6759…`,
Core `d6c82feb…`; os hashes completos constam dos relatórios.

Inventário: **166 outputs, 140 compilados, 73 exclusões; 691 objetos,
690 fontes, 728 inclusões**, sem inputs mais recentes que seus objetos.
A classificação de notices continua em 955 sem atenção adicional, 258
revisões, 142 heranças, 57 gerados e seis expressões. Não houve nova aprovação
de distribuição/licenças nem promoção de binários.

Esse é o aceite de regressão do perfil experimental existente. As opções de
retirada MPU/debug continuam desligadas por padrão. Teardown completo de
CPUState/dispositivos/RAM, referências globais e fechamento de produtores,
unload, adaptador CPU, descritores/eventos/sinais, DMA, segunda MCU e aceite
integral dos fatores de velocidade de 1× a 3× permanecem pendentes.

### 19/12/2026 — Reconhecimento de avisos GNU completos na auditoria

Corrigido o parser de notices: a cláusula GNU padrão termina em **“any later
version.”**, e não necessariamente em “License.”. O padrão anterior deixava
esses avisos completos como `unresolved-notice`. O reconhecimento novo exige
a cláusula inteira de permissão, família GNU, versão, referência à FSF e
opção explícita por versões posteriores. Não busca a palavra “later” em
parágrafos de garantia para completar uma permissão incompleta.

Foram reconhecidos **216 avisos já existentes**, sem reescrever bibliotecas:
158 LGPL-2.1-or-later, 56 GPL-2.0-or-later e dois LGPL-2.0-or-later.
O verificador confirmou cada testemunho nos comentários iniciais do mesmo
arquivo compilado, admitindo os include guards anteriores ao comentário.
Também confirmou que os bytes, conjunto de inputs, inventário, EXE/DLL e
aceite associado permanecem idênticos aos da auditoria anterior.

A conferência revelou ainda cinco textos com avisos GNU e permissivos;
eles foram movidos de `none` para revisão, sem escolher silenciosamente uma
das famílias: `block/monitor/bitmap-qmp-cmds.c`, `blockdev.c`,
`block/qapi-sysemu.c`, `hw/block/hd-geometry.c` e `hw/core/loader.c`.
O caso do loader também impediu que o novo reconhecimento substituísse o
aviso permissivo já identificado pelo parser anterior.

**Contagem atual da classificação:** 1.166 entradas sem atenção adicional;
252 pendentes, sendo 47 revisões de texto, 142 heranças, 57 gerados e seis
expressões. As 1.418 entradas continuam as mesmas. A contagem preliminar
de 1.171/247 foi corrigida antes do aceite para incluir os cinco avisos
mistos. Os números antigos de 955/463 ficam preservados nos relatórios
históricos; isso não representa bibliotecas reescritas ou revisão jurídica
concluída dos 1.166 casos.

Evidências: `engine/integration/qemu-static/results/2026-12-19-complete-gnu-notice-audit.json`
e `2026-12-19-complete-gnu-notice-delta.json`. O novo verificador reexecuta a
auditoria, confere identidades e permite apenas os reconhecimentos explícitos
e a sinalização mais conservadora de textos mistos. Não resolveu compatibilidade,
exceções, termos por contribuição nem aprovação de distribuição.

Passaram os 11 testes de notices (com subcasos de versões, alternativas,
cláusulas incompletas, avisos mistos, exceções, CRLF e contribuições históricas).
A suíte foi incluída no CTest; os **23 testes do motor** passaram. Core/EXE/DLL
do produtor aceito continuam sem alteração. As demais etapas do LQEMU,
incluindo teardown, adaptador, eventos, descritores, DMA e velocidade integral
até 3×, continuam abertas.

### 19/12/2026 — Dependências reais do áudio do hospedeiro

Antes de excluir o áudio do hospedeiro, foi inspecionada a tabela de símbolos
globais dos **690 objetos com proveniência de fonte** do produtor aceito.
O objeto de recurso `version.rc_version.o`, sem fonte resolvida no inventário,
fica explicitamente fora dessa inspeção. O script reproduzível
`engine/integration/qemu-static/inspect_audio_dependencies.py` registra hashes
do inventário, ferramenta, inspector, EXE/DLL, dos objetos de áudio e um digest
do conjunto de hashes de todos os objetos inspecionados. Resultado em
`engine/integration/qemu-static/results/2026-12-19-host-audio-dependencies.json`.

Há **oito fontes de áudio do hospedeiro** compiladas: `audio/audio.c`,
`audio/audio_win_int.c`, `audio/dsoundaudio.c`, `audio/mixeng.c`,
`audio/noaudio.c`, `audio/wavaudio.c`, `audio/wavcapture.c` e
`hw/audio/soundhw.c`. Foram encontradas **16 referências externas**, oriundas
de seis fontes: comandos QAPI gerados, máquina, propriedades de dispositivos,
replay de áudio, runstate e inicialização `vl.c`. Não são oito bibliotecas
reescritas nem oito exclusões já aceitas.

A dependência adicional do replay impede remover apenas `audio/meson.build`:
`replay/replay-audio.c` usa as conversões de amostras de `mixeng.c`. A próxima
implementação deve tratar esse caminho e os comandos/propriedades, rejeitando
explicitamente solicitações de serviços indisponíveis; precisa conferir o
link final, opções de inicialização, QMP e regressões STM32 antes de aceitar
qualquer exclusão. Referências indefinidas não provam execução, e esse mapa
estático não cobre integralmente chamadas indiretas ou resolução dinâmica.

O áudio do hospedeiro não substitui os sinais temporais de áudio do MCU/Core.
O próprio `hw/ssi/stm32_spi.c` atual declara I2S não modelado; portanto não há
aceite funcional de I2S STM32 a preservar ou declarar concluído. Implementar
I2S/DMA e conferir tempo/eventos nas velocidades **1,00×, 1,50×, 2,00×,
2,50× e 3,00×** continua sendo requisito do motor. Nenhum fonte instalado,
EXE/DLL/Core ou contagem de notices foi alterado por esta inspeção.

### 19/12/2026 — Exclusão de componente do áudio do hospedeiro

A composição `stage_mcu_profile.py` agora inclui `stage_mcu_host_audio.py`.
Ela retira os oito fontes de áudio identificados acima e também
`replay/replay-audio.c`, que dependia das conversões de `mixeng.c`. O arquivo
próprio `no-host-audio.c` mantém somente a fronteira de inicialização,
consulta vazia, ajuda e recusas. Não implementa `AUD_read`/`AUD_write` falsos,
não registra backend, timer, placa, callback ou saída de som. Os modelos
SPI/I2S/DMA não foram alterados por essa exclusão.

O EXE e a DLL recompilaram. O inventário de componente tem **682 objetos,
681 fontes e 720 inclusões**, sem inputs mais recentes que os objetos. O
produtor anterior aceito foi preservado em `dist-cpu-debug-before-host-audio`,
com EXE/DLL, inventário e os três arquivos Meson afetados, antes da instalação.
O verificador exige o inventário e hashes desse aceite e reproduz a projeção
dos arquivos Meson a partir da referência preservada.

`test_host_audio.py` observou o backend `none,id=host_audio_probe` no produtor
anterior e a lista vazia no novo, repetiu consultas e conferiu que estado CPU
e nós de bloco não mudaram. Passaram cinco recusas explícitas de inicialização
(`none`, `wav`, `dsound`, `-audio none` e `-audio none,model=ac97`), sem arquivo
WAV criado, e dois caminhos de ajuda. O pedido de propriedade na inicialização
confirma a propriedade ausente da máquina STM32. Pedidos QOM continuam recusados
pelo gate QOM anterior; eles **não exercitam os helpers internos de propriedade
de áudio**. As primeiras versões do teste presumiam incorretamente que esses
pedidos alcançariam o setter; a inspeção do gate corrigiu essa suposição, sem
alterar o comportamento do QEMU para satisfazer o teste.

`verify_host_audio.py` confirmou os nove fontes ausentes, 13 símbolos privados
ausentes nos dois binários e 13 símbolos de fronteira presentes, vinculando os
comandos/respostas ao mesmo produtor. Evidências em
`results/2026-12-19-host-audio-contracts.json` e
`results/2026-12-19-host-audio-component.json`, sob
`engine/integration/qemu-static/`. EXE `a54fd1f0…`, DLL `65242389…`.
O gate composto exige `--host-audio-contracts`, `--host-audio-reference-dir`
e `--host-audio-reference-acceptance` para qualquer produtor com essa fronteira.

Esse é um aceite de **componente**. A campanha composta para os novos bytes
foi iniciada com relatórios próprios `2026-12-19-host-audio-full-*`; nenhum
resultado antigo de runtime foi promovido para esses bytes. A conclusão da
campanha, promoção de binários, aprovação de distribuição/licenças e as demais
etapas do LQEMU não estão incluídas neste aceite de componente.

### 19/12/2026 — Aceite composto do perfil sem áudio do hospedeiro

Concluídas **18 fases bem-sucedidas** para EXE `a54fd1f0…`, DLL
`65242389…` e o mesmo Core `d6c82feb…`. O resultado está em
`engine/integration/qemu-static/results/2026-12-19-host-audio-full.json`,
com runtime e auditoria correspondentes. O registro
`engine/benchmarks/results/2026-12-19-host-audio-full-campaign.json`
preserva comandos, fontes/hashes dos 13 drivers locais, hashes de 105
relatórios e logs dos testes do motor/Core e das duas placas.

[M] Passaram **56 execuções diferenciais**, sem instabilidade da referência
imediatamente anterior; seis casos GDB do gate de runtime, seis recargas
MMIO, duas placas, CPU/FPU, 175.862 verificações de memória/76 snapshots,
853 da API/170 layouts e 2.138.451 de interfaces, preservando os digests.
Foram recoletados os contratos MPU e de debug para os novos binários,
incluindo 36 conexões GDB e quatro estados da dona. Também passaram os
contratos de CPU-AS/RCU, TCG, trabalho na dona, protocolo/I/O, fechamento
de sockets, objetos Windows, registros CPU, interoperação e parada nativa.
Os **23 testes do motor e os dois testes específicos do Core** passaram.

A primeira tentativa do verificador composto recusou a contagem de
consumidores dos cabeçalhos de memória: a exclusão de `soundhw.c` reduziu
de 129 para 128 os consumidores das quatro interfaces e de 27 para 26 os
de `address-spaces.h`. A falha, fonte do verificador anterior e saída estão
preservadas em `2026-12-19-host-audio-full-verification-failure.json`.
Não houve falha de runtime declarada nem alteração de produtor ou fixture
para a retomada. O gate foi reexecutado após ajustar a projeção dessa unidade.

`results/2026-12-19-host-audio-header-projection.json` conserva os registros
históricos Ninja das unidades excluídas e o registro atual da nova fronteira:
somente `hw/audio/soundhw.c` consumia os cinco cabeçalhos. Os registros dos
objetos removidos estão marcados como históricos/stale, não como compilação
nova. Os hashes dos cabeçalhos e a diferença entre os dois inventários foram
conferidos. A projeção exige a exclusão completa dos nove fontes; não aceita
uma redução arbitrária da contagem.

O gate de áudio também exige a diferença exata entre os inventários: nove
fontes retirados, o trace gerado `@build/trace/trace-audio.c` retirado, uma
fronteira própria adicionada e oito cabeçalhos privados excluídos. Todos os
demais fontes/cabeçalhos mantiveram os hashes. Quatro controles negativos
de evidências de áudio e quatro da projeção de memória foram recusados;
as evidências intactas passaram, incluindo replay do oráculo de 853 checks.
Resultados em `2026-12-19-host-audio-gate-controls.json` e
`2026-12-19-host-audio-memory-gate-controls.json`.

Inventário aceito: **169 outputs, 141 compilados, 82 exclusões declaradas;
682 objetos, 681 fontes e 720 inclusões**, sem inputs mais recentes que os
objetos. A auditoria agora cobre **1.401 entradas**, com **1.154 sem atenção
adicional e 247 pendentes**: 46 revisões, 139 heranças, 56 gerados e seis
expressões. A diferença frente às 1.418 entradas anteriores vem da exclusão
de dependências e adição da fronteira, não de novas bibliotecas reescritas
ou de aprovação de licenças.

Esse é o aceite de regressão do perfil experimental composto. Nenhum
binário distribuído foi promovido. CPUState/dispositivos/RAM, referências
globais, fechamento de produtores, unload, adaptador CPU/TCG, descritores,
fila de eventos, sinais, I2S/DMA, segunda MCU e aceite integral das cinco
velocidades até 3× continuam pendentes. As etapas originais permanecem abertas.

### 19/12/2026 — Primitiva de fatias TCG com Thumb real

Iniciado o adaptador real da etapa 2 em `engine/cpu/tcg/`. A primitiva
`lq_tcg_run_prepared` aplica um limite explícito à fatia já preparada pelo
scheduler, sem aumentar esse orçamento. Roda somente na thread dona, fora
do BQL, com icount preciso e sem replay. Ponteiros inválidos, contexto errado,
execução já ativa ou contadores inconsistentes são recusados antes de alterar
CPU/resultado. O par `icount_prepare_for_run`/`icount_process_data` continua
sendo responsabilidade do chamador. Zero não chama o executor.

`test_tcg_prepared_run.py` compila um executável de componente com os objetos
do produtor aceito sem áudio. Substitui somente o `main`, acrescenta os dois
objetos de fixture/primitiva e usa `--wrap=tcg_cpu_exec` para conduzir a chamada
real do TCG. O código Thumb é carregado na SRAM do Cortex-M4. A execução
continua no loop/thread real do QEMU; não é a CPU sintética da conformidade
anterior. O script confere hashes dos objetos e dos EXE/DLL antes/depois e
vincula o produtor ao aceite fornecido, preservando comandos de compilação,
link e execução, hashes da ferramenta, fixture e primitiva.

[M] Passaram **94 verificações em cada modo de relógio, legado e racional**,
com dez orçamentos `0, 1, 2, 3, 7, 31, 255, 65535, 65536, 70001`.
PC e registrador são conferidos por um oráculo C durante a execução e por
outro no relatório Python. Uma única chamada concedeu e consumiu 70.001
unidades, comprovando a passagem real pelo decrementador de 16 bits, não
somente a soma de várias fatias menores.

Também passaram pedido de saída já pendente sem instrução executada, zero
sem chamar o TCG, recusas de contexto/argumentos com resultado intacto e
pedido `UINT64_MAX` limitado a três unidades previamente preparadas. Um
programa separado faz leitura, incremento e escrita MMIO: ambos os callbacks
publicam a contagem intermediária, somando quatro unidades publicadas dentro
da fatia de oito. A primitiva ainda relata oito consumidas, apesar de
`icount_budget` mudar durante a execução. WFI para após uma unidade diante
de orçamento 16, preservando o estado `halted` e a exceção real. Total por
campanha: **201.383 unidades**, incluindo esses controles.

Evidências em `engine/integration/qemu-static/results/2026-12-19-tcg-prepared-slices.json`
e `2026-12-19-tcg-prepared-slices-rational.json`. A primitiva ainda não foi
instalada na composição EXE/DLL do perfil; seus hashes aceitos permanecem
os mesmos. O executável de componente não substitui esse produtor nem
constitui novo aceite composto do produto.

As unidades do decrementador podem incluir avanço intencional de espera;
não são automaticamente instruções aposentadas ou ciclos físicos. Não foi
registrada uma tabela `LqCpuEngine` parcial. Criação/destruição, memória,
IRQ/wakeup, saída pedida por outra thread durante execução, depuração,
save/load, contadores públicos e timestamps `LqCpuHost` continuam necessários
para concluir o adaptador. A etapa 2 e as demais etapas permanecem abertas;
esse teste não é aceite das cinco velocidades do sistema inteiro.

### 19/12/2026 — Saída por outra thread e despertar NVIC no adaptador

Acrescentadas duas funções internas ao adaptador em construção:
`lq_tcg_request_exit` publica o pedido atômico de saída do QEMU a partir de
outra thread; `lq_tcg_arm_set_irq` aplica o nível de uma entrada externa do
NVIC na thread dona, sob BQL e entre fatias. A função de IRQ valida CPU M,
índice e vínculo com o container ARMv7M realizado antes de usar suas GPIOs.
CPU e NVIC precisam permanecer vivos; não foi criada barreira de admissão
nem autorização de destruição concorrente.

`tcg-owner-controls-test.c` roda Thumb real com uma segunda thread nativa.
A leitura MMIO sinaliza que o guest entrou na instrução e aguarda o pedido
de saída. A segunda thread observa `CPUState.running`, chama a função de
saída e libera a leitura. A fatia retorna com **uma unidade executada**,
PC na instrução seguinte e R0=5; o incremento posterior não ocorreu. Na
retomada, oito unidades deixam R0=6, com somente uma leitura MMIO. O teste
também recusa a aplicação de IRQ a partir dessa thread estrangeira.

Em seguida, WFI executa uma unidade de orçamento 16 e deixa a CPU parada.
Um trabalho real enfileirado na dona verifica `halted`, PC e registradores
sem avanço do guest. Outro trabalho pulsa a IRQ externa 0, previamente
habilitada no NVIC. A linha sobe e baixa antes da retomada, deixando a
pendência arquitetural. Em 32 unidades, o handler em SRAM incrementa R7 uma
vez, faz exception return e o programa interrompido incrementa R6 uma vez.
O estado final confirma CPU acordada e número de exceção zero.

[M] Passaram **41 verificações em cada relógio, legado e racional**.
Também foram recoletadas as **94 verificações por relógio** das fatias
anteriores com a nova primitiva. Os relatórios anteriores e seus executáveis,
objetos e fontes foram preservados em `dist-tcg-prepared-before-owner-controls`
antes das recompilações; os novos relatórios usam prefixos próprios
`2026-12-19-tcg-owner-controls-*` e `2026-12-19-tcg-owner-prepared-*`.

Quatro controles negativos, nos dois relógios, executam wrappers exclusivos
da fixture que retornam sucesso sem efetivar a saída ou a IRQ. Os casos
sem saída falham na fronteira de instrução; os sem IRQ falham na exigência
da pendência real no NVIC. Esses quatro relatórios mantêm `passed=false`,
com resumo separado do aceite dos controles. Não há esses desvios nas
funções próprias do adaptador.

As duas falhas de montagem anteriores ao aceite foram preservadas com fonte
e saída. A configuração inicial tentava acessar os registradores privados
do NVIC pelo espaço global, corrigido para o espaço da CPU. Depois, a busca
de GPIO diretamente no objeto NVIC falhou: `qdev_pass_gpios` move o grupo
para o container ARMv7M. O adaptador agora confere esse vínculo e usa a porta
real do container. Não foram modificados o NVIC, a CPU ou o QEMU para fabricar
despertar. Evidências de falha em `2026-12-19-tcg-owner-controls-setup-failure.json`
e `2026-12-19-tcg-owner-controls-gpio-failure.json`.

Os EXE/DLL do produtor aceito sem áudio e seus objetos permanecem iguais,
conferidos antes/depois pelo driver. Os testes são executáveis de componente;
as novas funções ainda não foram instaladas no caminho de produção. A tabela
`LqCpuEngine` completa continua pendente, assim como criação/mapeamento,
depuração, save/load, contadores públicos, timestamps `LqCpuHost`, teardown
e as demais etapas. O ensaio de saída é sincronizado em MMIO; não mede
latência nem prova interrupção em todos os pontos de código arbitrário.
O aceite integral das cinco velocidades do sistema continua aberto.

Uma repetição do modo racional parou após a retomada, antes do marcador
final de despertar. A observação está preservada em
`2026-12-19-tcg-owner-rational-observation.json`, com fontes e hashes dos
artefatos guardados em `dist-tcg-owner-rational-observation`. O driver antigo
exigia sucesso antes de gravar o relatório retornado; portanto não registrou
o código de saída nem o indicador de timeout desse caso. Não foram inferidos
esses valores nem uma causa específica a partir da saída incompleta.

A fixture passou a enfileirar os dois callbacks sob o BQL usado pelo RR
para conferir seu predicado de ociosidade e entrar na espera. Solta o BQL
antes de aguardar a resposta da dona. Foram acrescentados marcadores de
WFI, observação da dona e pendência após baixar a linha. O driver agora
grava o relatório antes de testar sucesso. São correções do protocolo de
teste; a causa específica da observação anterior permanece não comprovada.
Com a fixture final, passaram os dois modos de componente, a regressão das
fatias e **mais dez processos novos por relógio** (20 repetições), com
resultado individual persistido em `2026-12-19-tcg-owner-controls-repeats.json`.
O registro `2026-12-19-tcg-owner-campaign.json` vincula os relatórios,
drivers e a referência preservada, distinguindo os testes positivos,
controles deliberadamente falhos e as observações anteriores sem aceite.

### 19/12/2026 — Memória de depuração do adaptador sem efeitos de MMIO

Implementado `lq_tcg_arm_debug_memory`, ainda como função interna do adaptador.
Suporta Cortex-M anteriores a v8 com um espaço de endereços, na thread dona,
sob BQL e entre execuções. Valida limites de 32 bits, buffer e todo o intervalo
antes da cópia. A consulta usa o mapa estático, sem pedir traduções IOMMU ou
acessos de dispositivo. RAM comum, ROM e ROMD ativa são elegíveis; MMIO,
buracos e tipos de RAM com semântica adicional são recusados. Referências das
seções consultadas são liberadas em todos os caminhos.

As leituras só publicam o buffer depois da transferência completa. As escritas
de depuração em RAM/ROM usam o backing com invalidação TCG/dirty tracking,
preservando a capacidade de programar ROM sem comandos MMIO. Não se reutiliza
cegamente `cpu_memory_rw_debug`: esse caminho pode executar leituras MMIO e
aceitar escritas que gravam a parte RAM de um intervalo misto.

[M] `tcg-debug-memory-test.c` passou **107 verificações por relógio**, legado
e racional: leitura/escrita entre dois RAMs, alias, ROM, ROMD ativa, zero,
argumentos/contextos inválidos e sete grupos de recusas. Abrange RAM seguida
de MMIO, MMIO direto, buraco, RAM de dispositivo, NVIC privado, overflow de
endereço e ROMD desativada. As recusas preservam buffer/backing e não chamam
MMIO. Um programa Thumb já traduzido produz R0=1; o adaptador troca a instrução
no mesmo endereço e a execução seguinte produz R0=7.

Seis controles negativos (três em cada relógio) preservam `passed=false`:
leitura nativa sem preflight, escrita nativa sem preflight e alteração direta
de backing sem invalidar tradução. A leitura em RAM/MMIO chamou o dispositivo
quatro vezes; a escrita alterou a cauda RAM para `0x9b` e retornou sucesso;
o patch sem invalidação continuou produzindo R0=1. O resumo dos controles é
separado dos relatórios deliberadamente falhos. Os desvios existem somente
na fixture; a função do adaptador não tem essas opções.

A primeira montagem repetia os testes que alternavam ROMD em cada retorno
sem progresso. Esses testes voltavam a gerar um pedido de saída, e a fixture
atingiu seu limite de mil chamadas sem completar os estágios de execução.
O resultado e o fonte foram preservados em
`2026-12-19-tcg-debug-memory-setup-failure.json`. A montagem agora ocorre uma
vez. O log final observa `exit_request=1` e uma fatia inicial de zero; o loop
normal consome o pedido e segue, sem limpar artificialmente flags da CPU.

Resultados em `engine/integration/qemu-static/results/2026-12-19-tcg-debug-memory-*`.
Os objetos e EXE/DLL aceitos continuam iguais, conferidos antes/depois pelo
driver; o componente novo tem seus próprios executáveis e objetos. Não foi
registrada uma tabela `LqCpuEngine` parcial nem instalada a função na composição
do perfil. API completa, registradores, depuração restante, save/load,
criação/mapeamento/destruição, eventos, sinais, DMA, segundo MCU e o aceite
integral das cinco velocidades continuam pendentes.
O registro `2026-12-19-tcg-debug-memory-campaign.json` vincula os oito
ensaios finais ao mesmo runtime e preserva separadamente a falha inicial
de montagem; os hashes de executáveis, objetos, fontes e driver foram
conferidos antes do commit.

### 19/12/2026 — Ponte de registradores sobre o despachante real do GDB

Implementadas `lq_tcg_gdb_get_le` e `lq_tcg_gdb_set_le` em
`engine/cpu/tcg/registers.inc`, com interface em `registers.h`. A ponte chama
os callbacks registrados pela CPU no despachante existente, sem reproduzir
o layout privado de `GDBRegisterState` ou codificar bases numéricas da FPU.
Aceita registros little-endian de 32 ou 64 bits, na thread dona, sob BQL e
entre execuções. Índices inválidos, larguras maiores e overflow de valor
de 32 bits são recusados; leituras falhas preservam valor/largura de saída.
Uma escrita não implementada pelo callback retorna `-ENOTSUP`.

O driver cria um executável de componente com um despachante composto:
inclui o fonte original completo e acrescenta a ponte própria. Não modifica
esse fonte no checkout QEMU nem sobrescreve seu objeto. A seleção do comando
de compilação usa o objeto **system** exato do inventário aceito; o mesmo
arquivo também tem uma variante user que não serve para esse runtime.
O driver confere a identidade do inventário, hash do fonte, objeto original,
substituição única no link e hashes dos demais objetos e EXE/DLL antes/depois.

[M] Passaram **185 verificações em cada relógio, legado e racional**.
Foram escritos/lidos os 16 registradores inteiros, D0–D15 e FPSCR; lidos
MSP, PSP, PRIMASK, BASEPRI, FAULTMASK e CONTROL. As máscaras reais do GDB
alinham SP/PC e preservam o campo de exceção do xPSR. No produtor medido,
D0 é 26, FPSCR 42 e MSP 43; os índices foram consultados no registro público
de features, sem embuti-los na ponte. O teste injeta somente na fixture um
registro de 128 bits para comprovar recusa e ausência de chamada ao setter.

As escritas também conduziram execução real: R0=9 seguido de `adds r0,#1`
produziu 10. Escrever D0=`0x400000003f800000` e executar `vmov r0,s0`
produziu `0x3f800000` (1065353216), conferindo o valor na CPU, além de
roundtrips pelo protocolo de callbacks. O código VFP da fixture foi
conferido pelo assembler/disassembler Cortex-M4/FPv4-SP-D16.

Seis controles negativos (três por relógio), exclusivos da fixture,
detectaram escrita ignorada, leitura de 64 bits truncada e sucesso falso
para escrita M-system não suportada. Esses relatórios mantêm `passed=false`,
com resumo separado. As funções da ponte não contêm esses desvios.
Resultados em `engine/integration/qemu-static/results/2026-12-19-tcg-registers-*`.

O backend original ainda tem setter M-system não implementado. A tentativa
de escrever MSP foi recusada e o valor permaneceu igual. Essa limitação
continua pendente, assim como a tabela `LqCpuEngine` completa, instalação
no perfil, breakpoints/watchpoints, save/load, criação/mapeamento/destruição
e as demais etapas. O despachante original e seus avisos foram preservados;
isso é uma ponte de integração, não uma reescrita da biblioteca GDB.
Não houve novo aceite composto nem promoção dos EXE/DLL do produto, e o
aceite integral das cinco velocidades do sistema continua aberto.
O registro `2026-12-19-tcg-registers-campaign.json` vincula os oito ensaios
finais ao inventário e ao despachante originais, incluindo os checks de
falha específicos dos controles negativos e os hashes dos novos objetos.

### Continuação: escrita M-system ARMv7-M no componente TCG

[M] `arm_system.c/.h` implementam a escrita de MSP, PSP, PRIMASK, BASEPRI,
FAULTMASK e CONTROL para ARMv7-M Main não seguro, excluindo v8-M.
O acesso exige CPU/NVIC vivos, thread dona, BQL e CPU entre fatias.
As pilhas são alinhadas e preservadas ao alternar SPSEL; máscaras recebem
suas larguras arquiteturais. CONTROL permite ao debugger restaurar
privilégio, ignora alteração de SPSEL em Handler e reconstrói os hflags.

O probe `system` compõe uma cópia do fonte ARM GDB com a substituição
única do setter antes vazio por `arm_system_gdb.inc`. Conserva os demais
callbacks, registro de features e avisos. Fonte, objeto, comando de
compilação e inventário originais são conferidos; os EXE/DLL aceitos
permanecem intactos. O probe histórico `registers` continua usando o
setter original ausente, mantendo válida sua evidência anterior.

[M] Passaram **203 verificações por relógio (legado e racional)**.
Código Thumb real confirmou restauração de privilégio e máscaras de
IRQ: PRIMASK, BASEPRI e FAULTMASK retiveram uma IRQ pendente até liberação.
Uma parada na entrada real do handler verificou MSP ativa, frame na PSP,
SPSEL ignorado em Handler e restauração da pilha após exception return.
Os oito controles negativos falharam sem timeout: setter original ausente,
omissão de reconstrução de hflags, descarte da troca de pilha e largura
incorreta de PRIMASK, em ambos os relógios. Os relatórios de execução
negativa mantêm `passed=false`; o resumo separado registra a recusa esperada.
Evidências: `engine/integration/qemu-static/results/2026-12-19-tcg-system-*`.

Este incremento fecha a lacuna de escrita M-system **no componente**.
Continuam pendentes a tabela pública LqCpuEngine completa, instalação no
perfil, save/load, criação/mapeamento/destruição e aceite composto.
A exigência de velocidade selecionável de 1,00x, 1,50x, 2,00x, 2,50x e
3,00x permanece transversal: preservar eventos, temporização virtual,
áudio e DMA, informar velocidade efetivamente atingida e validar o sistema
completo. Estes ensaios de registradores não constituem esse aceite.

A contagem vigente da auditoria de licenças permanece em **1.401 arquivos:
1.154 sem pendência e 247 pendentes** (46 revisão, 139 herança, 56 gerados,
6 expressão). Essa classificação não mede bibliotecas reescritas nem
percentual de conclusão do LQEMU; este componente não altera o inventário
de produção aceito.

### Continuação: pontos de depuração no componente TCG

[M] `engine/cpu/tcg/debug_points.c/.h` acrescentam controle de breakpoints
e watchpoints sobre as listas nativas do debugger. Exigem CPU viva na
thread dona, BQL e execução entre fatias. Inserção repetida da mesma
tupla é idempotente; remoção inexistente retorna `-ENOENT`. Watchpoints
aceitam leitura, escrita ou ambas, com parada antes do acesso; recusam
tamanho zero, overflow de 32 bits, EXEC e bits desconhecidos. Ao remover
o ponto atingido, limpam `watchpoint_hit` antes de liberar seu nó.

[M] O probe `points` passou **68 verificações em cada relógio**, legado
e racional. O programa Thumb `movs r0,#7; str r0,[r1]; ldr r2,[r1]; b .`
parou três vezes: antes do MOVS, antes da escrita (RAM ainda zero) e
antes da leitura (RAM sete, R2 ainda zero). Cada ponto foi removido,
o programa retomou, e R2 recebeu sete. Foram conferidos PC, natureza
read/write da parada, listas sem duplicação, remoções inexistentes,
combinação de acessos, intervalo entre páginas e último byte de 32 bits.

Seis controles, exclusivos da fixture, descartam inserção de breakpoint,
watchpoint de escrita e watchpoint de leitura nos dois relógios. Devem
falhar sem timeout; seus relatórios mantêm `passed=false`. Evidências
em `engine/integration/qemu-static/results/2026-12-19-tcg-points-*`.
O resumo da campanha vincula os relatórios por hash e conserva o driver.

Este é um adaptador aos mecanismos nativos retidos, não uma reescrita
da implementação de depuração nem mudança de sua licença. Não modifica
os EXE/DLL aceitos. A tabela LqCpuEngine completa, instalação no perfil,
save/load, criação/mapeamento/destruição e aceite das cinco velocidades
continuam pendentes. As unidades icount destes componentes ainda não
provam contagem de instruções aposentadas ou ciclos físicos.

### Continuação: MMIO ligado aos callbacks públicos LqCpuHost

[M] `engine/cpu/tcg/host_io.c/.h` ligam o MMIO nativo aos callbacks
`LqCpuHost.mmio_read/mmio_write`, com contexto e contador local por CPU.
O wrapper conserva o pareamento nativo icount prepare/process e fornece
o endereço absoluto, largura e ciclo desde zero do acesso, no último
ciclo da instrução. Essa convenção já era exigida pelo teste da API;
o comentário público foi explicitado. O cálculo usa a concessão original
e o saldo do decrementador, sem perder atualizações icount intermediárias.
São unidades icount do modelo, não ciclos físicos comprovados.

Cada callback recebe `LqMmioResult` zerado. `exit` pede saída nativa da
CPU após a instrução e fica registrado na fatia. As dicas de repetição
e validade são aceitas sem cache/saltos; os callbacks continuam sendo
chamados. Acessos fora de fatia/contexto ativo, sem permissão ou fora
do intervalo retornam erro de transação, sem callback do host. A soma
do contador recusa overflow, e fatias recusadas preservam o resultado.

[M] Passaram **277 verificações em cada relógio**, legado e racional.
O driver Python também comparou **28 eventos** com um oráculo independente
de endereços, tamanhos, ciclos e pedidos de saída. Código Thumb real fez
leituras/escritas de 8/16/32 bits em duas bases de região; pediu saída
por escrita e por leitura, retomou e executou fatias de uma unidade.
Uma fatia com **70.001 unidades** exercitou refill além de 16 bits antes
da última sequência de MMIO: contador final **70.037**, 16 leituras,
12 escritas e dois pedidos de saída atendidos nos PCs esperados.

Seis controles exclusivos da fixture deslocam o contador em uma unidade,
descartam o pedido de saída ou deslocam o endereço absoluto, nos dois
relógios. Seus relatórios de execução mantêm `passed=false`, sem timeout,
com falhas nas asserções específicas; o resumo separado vincula os hashes.
Resultados em `engine/integration/qemu-static/results/2026-12-19-tcg-host-io-*`.

O primeiro ensaio ampliado tentou executar uma fatia positiva imediatamente
após uma de orçamento zero, sem retornar ao agendador para nova preparação.
O teste falhou porque a concessão nativa já era zero. O relatório e fonte
da fixture foram preservados em `tcg-host-io-setup-failure.json`; a fixture
agora retorna pelo pareamento obrigatório antes de pedir a próxima fatia.

O chamador ainda é responsável pela vida da CPU, contexto, host e regiões,
e pela publicação/remoção dos mapeamentos. Este componente não instala
a tabela LqCpuEngine nem altera os EXE/DLL aceitos. Permanecem pendentes
a integração completa ao Core, save/load, criação/mapeamento/destruição,
contagem de instruções aposentadas, demais etapas e aceite das cinco
velocidades do sistema inteiro, incluindo áudio/DMA e múltiplas placas.

### Continuação: mapas ARMv7-M de RAM/MMIO e permissões de CPU

[M] `engine/cpu/tcg/arm_map.c/.h` implementam o mapeamento de buffers
emprestados e MMIO da ponte LqCpuHost no espaço nativo da CPU. Exigem
ARMv7-M Main não v8, um espaço de endereços, thread dona sob BQL e CPU
entre fatias. Recusam tamanho zero, overflow de 32 bits, flags inválidas,
MMIO executável e sobreposição com mapas próprios ou regiões da placa.
Mapas da mesma CPU são registrados na sua thread e retirados na destruição.

As permissões de leitura/escrita/execução dos buffers são aplicadas na
TLB após a tradução/MPU original, preservando as restrições nativas.
Páginas uniformes conservam o acesso direto pelo código traduzido;
limites internos à página exigem reverificação, incluindo o intervalo
inteiro do acesso. Isso cobre buffers com limites menores que os 32 bytes
da região mínima da MPU. A ponte `arm_map_fault.inc`, acrescentada em
uma cópia composta do fonte TLB original, entrega a falha pelo caminho
ARM existente. O inicializador recusa uso sem o hook de TLB instalado.
O inventário aceito vincula fonte/objeto/comando exatos; o original e os
demais objetos, EXE e DLL não são sobrescritos.

Cada região tem proprietário QOM próprio; as referências nativas mantêm
os metadados vivos após sua retirada do mapa. A remoção tira a região e
sua política, solicita invalidação de TLB/TBs e solta a referência do mapa.
O chamador mantém CPU, contexto IO, host e buffers vivos, fecha e drena
os usuários externos. Este componente não cria uma barreira de admissão
para DMA/outros produtores, nem prova o teardown completo da CPU/DLL.

[M] Passaram **139 verificações em cada relógio**, legado e racional.
Trocar o buffer de código no mesmo endereço mudou R0 de **1 para 9**,
sem reutilizar o código anterior. Uma referência à região antiga continuou
válida durante essa troca. RAM foi lida/escrita diretamente; MMIO chamou
o host em dois ciclos esperados e atendeu seu pedido de saída. Foram
observados quatro **MemManage reais**, com preservação dos registradores
e backing antes do handler e retorno real da exceção para o ponto seguro:
escrita em RO, leitura em WO, execução em NX e leitura de dois bytes
atravessando regiões adjacentes de um byte R/WO. O último caso aqueceu
a página com leitura permitida antes de tentar a leitura proibida.
No final, todas as regiões foram retiradas e o contexto reinicializado.

Seis controles, exclusivos da fixture, ampliam indevidamente permissão
de leitura/execução ou descartam a retirada de uma região, nos dois
relógios. Para as permissões ampliadas, as checagens de probe correspondentes
são omitidas somente no controle, para alcançar e detectar a ausência
da falha durante execução real. Os relatórios negativos preservam
`passed=false`; o resumo registra a recusa esperada, hashes e driver.
Evidências em `engine/integration/qemu-static/results/2026-12-19-tcg-mapping-*`.

Permanecem pendentes a instalação no perfil, tabela pública LqCpuEngine,
condução pela thread do Core, save/load, criação/destruição completa da
CPU e demais etapas. Esta integração reutiliza QOM/RAMBlock/TLB e a
entrega de falhas originais; não reclassifica suas licenças. Também não
conclui o aceite das cinco velocidades do sistema inteiro, áudio/DMA ou
múltiplas placas. A auditoria de produção permanece em 1.154 arquivos
sem pendência e 247 pendentes; o inventário aceito não foi alterado.

### Continuação: contagem nativa de instruções separada do tempo de espera

[C] `LqTcgPreparedResult` agora acrescenta `instructions`, separado de
`slots`. O delta vem do contador bruto nativo, publicado após a execução
antes de devolver o resultado. Icount preciso serializa as vCPUs, de modo
que esse delta corresponde à fatia da dona. O caminho `icount_cpu_skip`
avança o decrementador e tempo virtual sem incrementar esse contador.
A publicação ajusta o orçamento nativo; o `icount_process_data` obrigatório
continua aplicável. Isso usa a convenção de contagem de instruções do TCG,
sem afirmar aposentadoria ou temporização física de hardware.

[M] O probe `accounting` executou código Thumb real: um orçamento de oito
consumiu cinco unidades por skip nativo controlado durante MMIO e contou
**três instruções**. Outro orçamento de oito, sem skip, contou **oito**.
WFI contou uma; a CPU já parada e o orçamento zero não contaram instruções.
O total medido é **17 unidades de tempo e 12 instruções**. O skip é chamado
pela fixture no caminho nativo durante acesso real; não é ensaio da
descoberta automática de esperas. Argumentos inválidos preservaram também
o novo campo do resultado. O ensaio final também conferiu o contador bruto
nativo ao sair do loop principal: **12**, confirmando o total entre as
fatias e os retornos ao agendador, além dos deltas locais. São **31
verificações** no probe de contagem por relógio.

[M] Foram reexecutados os nove probes nos dois relógios: accounting,
fatias, saída/IRQ, memória de depuração, registradores, M-system, pontos
de depuração, callbacks host e mapeamentos. Os **18 ensaios positivos**
passaram. Quatro controles exclusivos da fixture substituem a contagem
por slots ou zero, nos dois relógios, e devem falhar na comparação de
três contra oito instruções. Os relatórios negativos mantêm `passed=false`;
o resumo separado vincula os ensaios e o driver por hash. Relatórios
históricos dos componentes anteriores não foram sobrescritos.
Evidências em `engine/integration/qemu-static/results/2026-12-19-tcg-accounting-*`.

Este incremento prepara os dois contadores necessários à API. Permanecem
pendentes os motivos de parada, tabela LqCpuEngine, condução pela thread
do Core, estado/reset, criação/destruição completa e demais etapas.
Os EXE/DLL aceitos não foram alterados. O aceite do sistema inteiro nas
cinco velocidades, incluindo áudio/DMA e múltiplas placas, continua aberto.

### Continuação: composição de LqRunResult e motivos de parada ARM

[M] `engine/cpu/tcg/arm_run.c/.h` compõem PC, tempo consumido, contagem
nativa de instruções e motivo de parada sobre a ponte de MMIO e a fatia
preparada. Exigem CPU/NVIC ARMv7-M Main não v8 vivos. Inicialização é feita
na dona sob BQL, entre fatias; a execução mantém o pareamento icount
externo e retorna fora de BQL. O pedido de saída é a única operação
permitida a outra thread: publica uma flag atômica e solicita `cpu_exit`.
O chamador ainda coordena a vida de CPU/IO/contexto e fecha/drena seus
produtores antes de liberar ou reinicializar esses objetos.

Orçamento completo produz BUDGET; pedido explícito/MMIO, yield ou prazo
nativo menor que o pedido produzem EXIT. WFI/CPU parada produzem SLEEP.
O lockup nativo que desliga o Cortex-M produz FAULT. No debug, watchpoint
atingido é reconhecido primeiro; passo precede breakpoint, espelhando o
comportamento nativo. A flag atômica é consumida uma vez na classificação;
pedidos observados convertem paradas comuns em EXIT e preservam causas
de debug/falha. Recusas não executam nem modificam o resultado do chamador.

[M] Passaram **105 verificações em cada relógio**, legado e racional,
em **14 fases** cobrindo os sete motivos. Um oráculo Python independente
conferiu os 14 pares de PC/contadores/exceção/motivo. Os casos incluíram
breakpoint antes da instrução; passo terminando num endereço com breakpoint;
watchpoint antes da escrita, remoção e retomada; saída de MMIO; saída pedida
por thread estrangeira durante MMIO, antes do ADD seguinte; pedido pendente;
prazo menor; WFI, orçamento zero durante sono e pedido de saída nesse estado;
IRQ real com handler/exception return; e lockup real por UDF com vetor de
HardFault inacessível. O wake usou NVIC/IRQ nativos, sem forçar `halted=0`.

O resultado preserva também a exceção nativa. Retornos que exigem serviço
interno, como EXCP_ATOMIC, usam status separado e `has_stop=false`, sem
serem anunciados como falha do firmware. O ensaio desse status usa executor
sintético devolvendo EXCP_ATOMIC e verifica preservação do pedido pendente;
**não executa nem aceita o fallback atômico real do guest**. O backend
completo ainda deve concluir e contabilizar esse serviço antes de publicar
um resultado da API.

O primeiro ensaio pressupôs prioridade de breakpoint sobre passo e falhou.
Uma segunda observação mostrou passo concluído; o código nativo confirma
que o passo ignora breakpoints. A fixture passou a separar a parada por BP
do passo que termina em endereço com outro BP, e o classificador foi
ajustado à prioridade nativa. Os dois relatórios e fontes observados foram
preservados. Oito controles exclusivos da fixture, quatro por relógio,
detectaram passo rotulado BP, sono rotulado orçamento, lockup rotulado sono
e pedido de saída descartado; seus relatórios mantêm `passed=false`, sem
timeout. O resumo vincula hashes, controles, observações e driver.
Evidências em `engine/integration/qemu-static/results/2026-12-19-tcg-run-*`.

Esta composição permanece na dona nativa e não registra ainda a tabela
LqCpuEngine. Estado/reset, serviços nativos restantes, criação/destruição
completa, condução pela thread do Core, instalação no perfil e demais
etapas continuam pendentes. Os EXE/DLL aceitos e a auditoria de produção
não mudaram. O aceite das cinco velocidades do sistema inteiro, incluindo
áudio/DMA e múltiplas placas, continua aberto.

### Continuação: reset isolado do núcleo ARMv7-M

[M] `engine/cpu/tcg/arm_reset.c/.h` aplicam os resets nativos da CPU,
NVIC, SysTick e DWT, na dona sob BQL entre fatias. Validam modelo ARMv7-M
Main não v8, vínculos ao container realizado, dispositivos internos e
ausência de reset em andamento. Exigem icount preciso sem replay e sem
instruções pendentes de contabilização. Todos esses testes precedem a
primeira alteração do estado.

O reset nativo zera os decrementadores. O adaptador também cancela o
orçamento preparado: ele não pode ser interpretado como instruções que
rodaram no `icount_process_data` posterior. O chamador encerra o pareamento
e prepara uma nova fatia antes de executar. SYSTEM conserva o contador
local da API; POWER o zera. Nenhum dos dois rebobina o relógio compartilhado
ou contador nativo, nem altera frequência, RAM, flash ou periféricos externos.
O reset completo da placa ainda deve ser coordenado pelo MCU Engine/Core.

Os níveis externos ainda altos são guardados e reaplicados pelo GPIO do
container após reset do NVIC/CPU. Uma pendência de pulso antigo desaparece;
uma fonte fisicamente mantida alta volta a pendente com a IRQ inicialmente
desabilitada. Estado ativo e máscaras internas são reinicializados. Pedidos
do cliente anteriores à fronteira do reset são descartados; os posteriores
permanecem. Não se sobrescrevem flags nativas de saída/trabalho. Pontos
GDB e configuração de passo são mantidos, mas ponteiro e flags do watchpoint
atingido são limpos. Vida dos objetos e coordenação dos produtores continuam
sob responsabilidade do chamador, sem nova barreira de admissão neste passo.

[M] Passaram **313 verificações por relógio**, legado e racional, com
**seis resets: três POWER e três SYSTEM**. O teste cobriu execução normal,
IRQ ativa, WFI, watchpoint e lockup reais, com retomada do firmware. Conferiu
SP/PC/Thumb e vetor de boot; máscaras/MPU/D0; SysTick/DWT/NVIC; contadores;
pontos GDB e passo habilitado; memória e frequência. GPIO/RCC reais da placa
mantiveram os valores configurados, assim como SRAM e flash. O frame salvo
na SRAM foi preservado durante POWER dentro do handler. A IRQ alta voltou
a pendente, foi habilitada e entrou no handler real. Após o reset de um
watchpoint atingido, o breakpoint no boot foi corretamente identificado.

O contador bruto ao sair do loop principal totalizou **10 instruções**,
sem cobrança das concessões canceladas. O driver Python também comparou
os seis estados pós-reset com uma tabela independente de tipo, contador
local, IRQ, contador nativo e PC. Dez controles exclusivos da fixture
(cinco por relógio) detectam apagamento indevido do contador em SYSTEM,
perda da IRQ alta, hit antigo restaurado, saldo de orçamento mantido e
SysTick não resetado. Os relatórios negativos mantêm `passed=false`, sem
timeout; o resumo vincula hashes e driver. Evidências em
`engine/integration/qemu-static/results/2026-12-19-tcg-reset-*`.

Esta é uma integração com o reset nativo retido, não uma reescrita dos
seus mecanismos ou reclassificação de licenças. A tabela LqCpuEngine,
save/load, serviços nativos restantes, criação/destruição completa,
execução na thread do Core, instalação no perfil e demais etapas continuam
pendentes. Os EXE/DLL aceitos e o inventário de produção não mudaram.
O aceite das cinco velocidades do sistema inteiro, incluindo áudio/DMA
e múltiplas placas, continua aberto.

### Continuação: invalidação explícita de código por backing (20/12/2026)

[M] `lq_tcg_arm_invalidate`, em `engine/cpu/tcg/debug_memory.c/.h`, liga
a operação explícita de invalidação da CPU aos blocos traduzidos nativos.
É usada depois de uma alteração direta do backing pelo chamador. Conserva
a mesma política de contexto e pré-validação integral da memória de
depuração: dona sob BQL, entre fatias, Cortex-M não v8 com um espaço de
endereços, RAM/ROM/backing ROMD ativo elegíveis. Intervalos com overflow,
MMIO, buraco ou armazenamento não elegível são recusados antes de qualquer
invalidação. Zero bytes não faz trabalho. Não chama callbacks de MMIO.

Cada trecho é convertido para o offset de RAMBlock e último byte inclusivo
antes da chamada nativa. O namespace não é o endereço do guest. Isso também
remove traduções de aliases do mesmo backing. O adaptador não escreve
memória; sincronização e dirty tracking da alteração pertencem ao chamador.

[M] Passaram **54 verificações por relógio**, legado e racional, com seis
fases de execução Thumb real. Código aquecido pelo endereço original e por
alias produziu R0=1; após patch direto e invalidação, ambas as entradas
produziram R0=7. A ROM passou de R0=3 para R0=9. Foram conferidos os offsets
e últimos bytes de uma faixa atravessando dois RAMs; pedidos recusados
que alcançavam MMIO/buraco/NVIC não emitiram invalidações parciais.
Um oráculo Python separado comparou os seis resultados e PCs.

Quatro controles exclusivos da fixture (dois por relógio) descartam a
invalidação ou usam endereços do guest como offsets de RAM. Em todos eles,
o programa ainda produziu **R0=1 quando deveria produzir 7**, e o teste
falhou sem timeout. Os relatórios negativos mantêm `passed=false`.
As regressões do acesso de depuração original também passaram, com **107
verificações por relógio**, pois o novo método compartilha essa unidade.
O resumo vincula oito relatórios e driver por hash. Evidências em
`engine/integration/qemu-static/results/2026-12-20-tcg-invalidate-*`.

Esta mudança não instala o componente no perfil nem altera os EXE/DLL
aceitos. Tabela pública LqCpuEngine, save/load, serviços nativos restantes,
criação/destruição completa, condução pela thread do Core e demais etapas
continuam pendentes. O aceite das cinco velocidades do sistema inteiro,
incluindo áudio/DMA e múltiplas placas, continua aberto.

### Continuação: conclusão do serviço atômico nativo (20/12/2026)

[M] `lq_tcg_arm_run_resolved`, em `engine/cpu/tcg/arm_run.c/.h`, acrescenta
um laço de serviço sobre o método bruto. EXCP_ATOMIC é concluído pelo passo
exclusivo nativo dentro da mesma concessão, contexto MMIO e medição de
instruções. Falta de saldo ou pedido de saída interrompe antes do passo;
a instrução pendente é retomável. Outros retornos não reconhecidos mantêm
status separado e `has_stop=false`. O campo `atomic_services` conta chamadas
do serviço, sem acrescentá-las à contagem de instruções. Um escopo TLS
transitório recusa execuções aninhadas na mesma dona e é retirado ao retornar.
O método bruto anterior continua disponível, inclusive seu ensaio sintético.

O perfil normal é serial e usa o caminho serial de compare/exchange.
O novo probe verifica esse caso, depois solicita conservadoramente geração
CF_PARALLEL **na única CPU** para provocar o retorno real sobre uma célula
de memória normal atendida por callbacks. Esse artifício de cobertura
não aceita agendamento paralelo de múltiplas vCPUs nem transforma o
icount atual em um backend MTTCG. Os bytes LDREX/ADD/STREX foram montados
e desmontados pelo toolchain Cortex-M4 disponível.

[M] Passaram **93 verificações por relógio**, legado e racional, em oito
fases, com oráculo Python independente de validade/motivo/PC/contadores/
serviços/valor/escritas. A operação serial e o fallback real atualizaram
a célula de 16 para 17 uma única vez. Quatro escritas de fallback ocorreram
sob exclusão nativa. Orçamento de duas instruções parou antes de STREX,
e a retomada com uma instrução a concluiu. Outra thread pediu saída entre
o retorno atômico e o passo; a célula permaneceu 16, sem escrita, até a
retomada. A saída de MMIO foi atendida após concluir STREX, sem executar
o branch seguinte. Os timestamps dos callbacks foram conferidos; o total
nativo ao sair do loop foi **15 instruções**, sem cobrar a tentativa
devolvida como EXCP_ATOMIC. A recursão no callback foi recusada sem alterar
o resultado. O caso de serviço desconhecido continua sintético e explícito.

Oito controles exclusivos da fixture (quatro por relógio) detectam passo
descartado, pedido de saída ignorado, contagem apagada e execução sem
exclusão. Seus relatórios finais mantêm `passed=false`, sem timeout.
As regressões dos métodos brutos passaram nos dois relógios: **105
verificações de parada e 313 de reset por relógio**. O resumo vincula
14 relatórios finais, observações e driver por hash.

O controle de execução sem exclusão inicialmente entrou em repetição e
atingiu timeout. A primeira correção limpou somente flags do próximo TB;
um segundo timeout mostrou que isso era insuficiente. A inspeção do fonte
confirmou que `tcg_cpu_init_cflags` usa um setter acumulativo (OR), portanto
não removia CF_PARALLEL. O controle passou a remover explicitamente esse
bit e as flags pendentes, permitindo observar a escrita indevida fora da
exclusão. As duas observações de timeout são preservadas separadamente,
com resumos compactos no repositório e relatórios completos, executáveis,
objetos e fontes congelados em `q9/dist-tcg-atomic-timeout*-observation`.
O driver agora limita a impressão de logs grandes, conservando a saída
completa no JSON. Esses timeouts pertencem ao controle defeituoso, não
aos casos normais do adaptador. Evidências em
`engine/integration/qemu-static/results/2026-12-20-tcg-atomic-*`.

Tabela pública LqCpuEngine, save/load, criação/destruição completa,
execução na thread do Core, integração no perfil, suporte a agendamento
paralelo e demais etapas continuam pendentes. Os EXE/DLL aceitos não
foram alterados. O aceite das cinco velocidades do sistema inteiro,
incluindo áudio/DMA e múltiplas placas, continua aberto.

### Continuação: fase do ptimer na restauração isolada da CPU (20/12/2026)

[M] `engine/cpu/tcg/ptimer_rebase.inc/.h` acrescenta a translação dos
timestamps de um ptimer nativo já restaurado. É um pré-requisito do save/load
isolado: a CPU pode voltar ao seu estado anterior, mas o relógio compartilhado
não deve voltar com ela. Os prazos do SysTick precisam acompanhar a diferença
entre o instante do snapshot e o instante da restauração, conservando o tempo
restante até o disparo e a fração do período.

O componente usa a estrutura privada original pela composição integral de
`hw/core/ptimer.c`, vinculada ao fonte, objeto e inventário do produtor aceito.
Não duplica o layout nem altera o checkout nativo ou os EXE/DLL de produção.
Desloca `last_event`, `next_event` e o prazo do timer pendente; contador,
limite, período e parte fracionária não são recalculados. Requer BQL, timer
vivo e ausência de transação/dispatch concorrente. Deslocamento negativo,
contexto inválido e overflow são recusados antes de qualquer alteração.
A opção de validação confere toda a translação sem aplicá-la. Isso não é
um validador de entradas VMState arbitrárias nem a implementação de load.

O ensaio usa **ptimer, fila de timers e serialização VMState nativos**,
com fonte de tempo virtual controlada na fixture, sem executar a CPU.
Abrange periódico integral, frequência de 3 MHz com período fracionário,
política usada pelo SysTick e disparo único; preserva o payload serializado
antes/depois de recusas, confere os três caminhos de overflow e verifica
os instantes de disparo e o período seguinte. O oráculo Python compara
quatro linhas com valores fixos. Rodar a fixture nas configurações legado
e racional não equivale a validar o avanço real desses relógios, pois a
fonte temporal deste ensaio é controlada. A integração com execução real
da CPU e o snapshot completo de CPU/NVIC/SysTick/DWT seguem pendentes.

[M] Passaram **667 verificações em cada configuração**, legado e racional.
Quatro controles finais descartam o ajuste ou acrescentam um nanosegundo;
todos falham sem timeout, especificamente no contador restaurado ou nos
timestamps serializados. A campanha exige essas evidências de falha, além
do retorno não zero. As regressões de reset com execução real da CPU passam
com **313 verificações por relógio**. O resumo vincula oito relatórios
finais e os drivers por hash, em `2026-12-20-tcg-ptimer-campaign.json`.

Observações de desenvolvimento ficam preservadas nos relatórios
`2026-12-20-tcg-ptimer-*-development.json`. A primeira tentativa atingiu
timeout porque `qemu_clock_advance_virtual_time` depende de um setter que
este acelerador TCG não fornece; o laço não avançou. Os fontes, binário,
objetos e relatório desse ensaio estão congelados fora do checkout em
`q9/dist-tcg-ptimer-clock-observation`. Depois, a fixture precisou copiar
o payload antes de `qemu_fclose`, pois fechar o canal libera seu buffer
mesmo com outra referência ao objeto. Uma execução posterior terminou
normalmente, mas o oráculo Python ainda esperava 77 ns no primeiro prazo
da política SysTick; o código nativo e a linha observada mostram 67 ns:
o período extra é aplicado na recarga seguinte. O oráculo foi corrigido
e essa observação mantém `passed=false`.

Na revisão dos controles, a primeira versão do descarte ainda interceptava
o teste de ponteiro nulo e falhava antes de chegar à translação real.
Esses relatórios foram separados como `*-drop-guard-development.json`;
o resumo anterior também foi preservado como observação de desenvolvimento,
não como aceite final. A injeção passou a atuar apenas sobre timer não nulo
e deslocamento positivo, e o gate passou a exigir a falha específica de fase.
O índice `2026-12-20-tcg-ptimer-clock-observation-index.json` vincula por hash
os artefatos congelados do primeiro timeout, conferidos contra seu relatório.

Esta mudança prepara a restauração dos temporizadores; não conclui save/load,
registro da tabela LqCpuEngine, lifecycle ou condução pelo Core. Mantém o
requisito das velocidades 1,00×, 1,50×, 2,00×, 2,50× e 3,00× sobre o sistema
inteiro, com frequências virtuais e ordenação de eventos preservadas.

### Continuação: produtor do snapshot de CPU e blocos internos (20/12/2026)

[M] `lq_tcg_arm_save`, em `engine/cpu/tcg/arm_snapshot.c/.h`, produz o
estado nativo de CPU/common, ARM, NVIC, SysTick e DWT. Não inclui RAM/flash,
periféricos da placa nem configuração dos pontos de depuração do host.
Requer a dona sob BQL, entre fatias, icount preciso sem replay, Cortex-M
ARMv7-M Main não v8 e hierarquia realizada de CPU/NVIC/SysTick/DWT fora
de reset. Contextos em execução, MMIO ativo e concessão icount inconsistente
são recusados. O formato é experimental, específico do produtor/modelo;
não constitui uma ABI de migração entre versões do simulador.

O snapshot completo é construído em armazenamento temporário. O destino
só é copiado depois de todas as seções terminarem com sucesso. `buf=NULL`
consulta o tamanho necessário; buffer curto retorna `-ENOSPC`, publica o
tamanho e preserva todos os bytes do destino. Outros erros preservam os
dois outputs. A serialização não rebobina nem avança o relógio global ou
os contadores da CPU. Os hooks nativos de pré/pós-save são conservados.

O cabeçalho big endian de **160 bytes** tem magic `LQARMSS` com terminador
zero, versão própria 1, tamanho total, tamanho de cabeçalho e cinco seções.
Inclui instante virtual, ciclos locais, halt reason, event register e
crash flag, além de quantidade de IRQs/bits de prioridade/regiões MPU,
períodos dos clocks de SysTick/DWT, features e nome QOM do modelo.
Halt reason não consta no VMState ARM nativo; event/crash têm subseções
que podem ser omitidas quando zero, por isso seus valores também ficam
explícitos no cabeçalho. Cada seção tem tag, versão nativa, comprimento,
campo reservado zero e payload VMState com sentinela final zero.
As versões medidas são **1/22/4/3/1**, respectivamente.

[M] O probe produz quatro snapshots a partir de execução Thumb real:
estado básico após MOVS/ADD; estado enriquecido com FPU, máscaras, segundo
SP, MPU, monitor exclusivo, IRQ pendente/nível alto, SysTick e DWT; WFI;
e lockup por falha ao ler o vetor de HardFault. Os blobs medem **5.039 ou
5.087 bytes** neste produtor. Dois roundtrips diagnósticos usam apenas
os próprios blobs internos, fazem reset dos valores padrão e restauram
as seções no mesmo instante sob BQL. O novo save reproduz todos os bytes;
também são conferidos valores de registradores/FPU/MPU/IRQ/SysTick/DWT.
Esse decodificador existe somente na fixture e não é o load público.

O oráculo Python lê os binários independentemente, verifica cabeçalho,
limites/ordem/versões/sentinelas de todas as seções, estado de registradores,
NVIC e quatro linhas de resultados fixos. Os payloads ficam preservados
em base64 nos relatórios, junto dos hashes. Os testes também verificam
recusa em outra thread real, contexto sem BQL, MMIO ativo, concessão
inconsistente e preservação do destino curto e da cauda do buffer completo.
A medição antes/depois de cada fatia confirma **quatro unidades nativas**:
duas do trecho Thumb, uma de WFI e uma da tentativa UDF que causa lockup.
Isso mede o contador nativo deste perfil, não aposentadoria de hardware.

[M] Passaram **331 verificações por relógio**, legado e racional. Seis
controles exclusivos da fixture adulteram os ciclos do cabeçalho, omitem
o NVIC ou escrevem indevidamente no destino curto. O gate exige falha
sem timeout no ponto específico esperado, não apenas retorno não zero.
As regressões passam com **313 verificações de reset e 93 de operações
atômicas por relógio**. `2026-12-20-tcg-snapshot-campaign.json` vincula
12 relatórios finais, observações e drivers por hash. O índice da primeira
observação confere fontes, executável e blobs congelados contra seu
relatório, sem promover o timeout a aceite.

As observações `2026-12-20-tcg-snapshot-*-development.json` mantêm
`passed=false`. Na primeira, os três primeiros snapshots e os dois
roundtrips já tinham passado, mas a fixture esperava outro dispatch
da CPU adormecida para preparar o lockup e atingiu timeout. O reset de
transição passou a ocorrer antes de devolver o controle ao escalonador.
Fontes, executável, objetos, blobs e relatório dessa observação estão
congelados em `q9/dist-tcg-snapshot-wfi-observation`. A execução seguinte
produziu os quatro snapshots, mas ainda exigia total nativo três; a
telemetria por fatia confirmou a cobrança da tentativa UDF, e o oráculo
foi corrigido para quatro sem alterar a contabilidade do backend.

Permanecem pendentes o load validado, restauração em um instante posterior
com translação de SysTick/DWT, política de compatibilidade entre produtores,
registro da tabela LqCpuEngine, criação/destruição completa e execução na
thread do Core. O produtor não foi integrado aos EXE/DLL aceitos nem reduz
o escopo das demais etapas. O aceite das cinco velocidades do sistema
inteiro, incluindo áudio/DMA e múltiplas placas, continua aberto.

### Continuação: pré-validação externa do snapshot sem restauração (20/12/2026)

[M] `lq_tcg_arm_snapshot_envelope`, em `arm_snapshot_envelope.c`, confere
a estrutura externa antes de expor views das cinco seções. Usa a mesma
guarda de dona/modelo do produtor, agora compartilhada por
`arm_snapshot_internal.h` e `arm_snapshot.c`. Não aloca canais de migração,
não invoca hooks VMState e não altera CPU, controladores, memória ou relógio.
A view só é publicada quando toda a pré-validação termina com sucesso;
qualquer recusa preserva todos os bytes do output. Entrada/output sobrepostos
também são recusados. As views tomam emprestado o buffer, que deve continuar
vivo e imutável durante seu uso.

São conferidos magic, versão própria, tamanhos, quantidade de seções,
halt reason/booleanos, nome completo do modelo com padding zero, features,
quantidades de IRQs/bits de prioridade/regiões MPU e períodos atuais dos
clocks. Timestamp futuro ou fora do intervalo assinado é recusado. O
deslocamento calculado é o instante compartilhado atual menos o instante
salvo; ciclos locais continuam sendo apenas metadados do snapshot. Cada
seção precisa ter tag/ordem e versão nativa exatas, reservado zero, tamanho
não nulo dentro do buffer e sentinela final zero, sem bytes extras ao fim.
Os códigos distinguem argumento/contexto inválido, tamanho excessivo,
formato malformado, versão não suportada, incompatibilidade de modelo/clock
e timestamp fora do intervalo.

**Sucesso nessa função não autoriza `vmstate_load_state`.** O conteúdo
nativo das seções ainda não é validado. A fixture torna essa limitação
explícita: altera a prioridade de reset do NVIC para um valor inválido e
confere que a estrutura externa ainda passa, sem enviar o payload adulterado
ao loader. Validação de campos/subseções, compatibilidade completa dos
clocks, defaults omitidos, aplicação e restauração em outro instante seguem
pendentes. O load completo precisará copiar/validar os conteúdos antes de
qualquer mutação, inclusive para impedir que alterações no buffer emprestado
entre verificação e uso comprometam a restauração.

[M] O ensaio cobre **40.676 recusas por configuração**: todos os prefixos
dos quatro snapshots, também com tamanho total adulterado para coincidir
com o prefixo; mutações de cada byte de identidade/modelo/clock, cabeçalhos
das cinco seções e sentinelas; timestamp futuro, trailing bytes, contexto
inválido e preservação integral do output. Ao final, o save reproduz os
bytes originais, e os contadores de chamadas VMState confirmam que a
pré-validação não chamou save/load nativos. A parte normal do probe mantém
os dois roundtrips diagnósticos de blobs confiáveis no mesmo instante.

[M] Passaram **81.776 verificações em cada relógio**, legado e racional.
Seis controles novos detectam aceitação indevida de magic/clock e alteração
do output ao recusar. Também foram repetidos os seis controles do produtor
(ciclos adulterados, NVIC omitido e destino curto modificado), todos com
falha específica e sem timeout. As regressões passaram com **313 checks
de reset e 93 de operações atômicas por relógio**. O resumo
`2026-12-20-tcg-envelope-campaign.json` vincula **18 relatórios finais**,
observações e drivers por hash; os oito payloads dos casos positivos são
preservados nos próprios relatórios.

O primeiro ensaio assumia que uma instrução WFI bastaria para publicar
um instante compartilhado posterior. A execução foi recusada pelo assert
da fixture, não pelo leitor. O rerun de inspeção registrou **saved=125 ns,
now=125 ns, shift=0**. O clock compartilhado deste perfil não avançou nesse
limite em que a CPU já estava adormecida. A fixture passou a executar um
NOP em uma fatia ativa antes de WFI, conservando execução nativa real:
**saved=125 ns, now=187 ns, shift=62 ns**. O oráculo Python cruza esses
instantes com os cabeçalhos dos blobs e a telemetria de instruções. O novo
total é cinco unidades nativas: MOVS/ADD, NOP, WFI e tentativa UDF.
Os dois relatórios de desenvolvimento mantêm `passed=false`; a primeira
fixture, fontes, binário, objetos e blobs estão congelados em
`q9/dist-tcg-envelope-time-observation`, com índice e hashes conferidos.

O backend público completo, load validado e aplicação com translação de
SysTick/DWT ainda estão pendentes. Os EXE/DLL aceitos não foram modificados;
essa camada não substitui o restante das etapas nem o aceite das cinco
velocidades com áudio/DMA e múltiplas placas.

### Continuação: leitura validada dos payloads de NVIC/SysTick/DWT (20/12/2026)

[M] `lq_tcg_arm_snapshot_controllers`, em
`engine/cpu/tcg/arm_snapshot_controllers.c/.h`, acrescenta um leitor limitado
às três seções dos controladores internos, depois da pré-validação externa.
Produz uma estrutura própria com valores, sem ponteiros emprestados para o
payload e sem chamar callbacks de migração ou alterar dispositivos. O output
só é publicado quando todas as três seções terminam com sucesso; recusas
preservam todos os seus bytes. Sobreposição entre entrada e output é recusada.
O buffer de entrada precisa permanecer imutável durante a chamada.

O NVIC é lido campo a campo para os 512 vetores do formato v4. São conferidas
as prioridades fixas de reset/NMI/HardFault, o intervalo das outras prioridades,
os quatro booleanos, ausência de nível nas exceções internas, PRIGROUP e o
fim exato da seção. Não há cópia de layout privado de VecInfo nem chamada
de `nvic_post_load` para validar dados externos.

O leitor de clocks confere período e multiplicador/divisor com o objeto
atual, incluindo a subseção opcional nativa `clock/muldiv`, versão 1.
Usa a forma canônica esperada para o clock atual, sem tentar interpretar
os bytes do campo seguinte como outra subseção. A fixture gera os payloads
opcionais pelo serializer nativo, usando razões 2/3 e 3/5 em clocks folha,
e repõe as razões originais. Também testa nomes, versões e valores adulterados.
Um blob com essas razões deixa de ser aceito depois de repor os defaults.

No SysTick são conferidos bits de controle, modo periódico ou desligado,
limite/delta de 24 bits, período inteiro/fracionário correspondente ao clock
selecionado e consistência de habilitação/prazo pendente. O campo legado
`tick`, sem uso no produtor atual, precisa ser zero e permanece zero.
Os timestamps last/next e o prazo pendente são projetados pelo deslocamento
da pré-validação externa; negativos, adição com overflow, ordem inválida
ou prazo divergente de next são recusados. Timer desligado conserva o
sentinela de prazo -1. Controle ENABLE com timer já desligado continua
possível, como na expiração com reload zero do modelo nativo.

No DWT são conferidos bits fixos/escrevíveis de CTRL, máscara de DEMCR,
consistência de MON_EN com o NVIC e a projeção sem overflow de `since_ns`.
O contador e o período fracionário não são recalculados. A projeção de um
snapshot ativo de SysTick/DWT, obtido antes do NOP/WFI, preserva CYCCNT=123
e desloca os prazos em **62 ns**: last passa de 125 para 187 ns, next/prazo
de 187 para 249 ns e since de 125 para 187 ns. É uma estrutura de valores
projetados; os valores ainda não são aplicados aos dispositivos.

[M] O oráculo Python `snapshot_controller_oracle.py` lê independentemente
os binários nativos e compara seis linhas: quatro snapshots normais, um
com razões de clock opcionais e a projeção posterior do snapshot ativo.
Os cinco blobs usados pelo oráculo são preservados nos relatórios. A fixture
verifica cada vetor contra o NVIC vivo, todos os prefixos dos três payloads
com envelope ainda válido, prioridades/booleanos/grupo, clocks, campos de
SysTick/DWT e overflow dos quatro timestamps relevantes. Depois, o save
reproduz os bytes originais. Os contadores de chamadas nativas verificam
que a leitura dos payloads não executou save/load nativos.

[M] Passaram **23.145 casos dos controladores e 130.172 verificações por
relógio**, legado e racional, incluindo a regressão da estrutura externa.
Oito controles exclusivos da fixture detectam prioridade de reset inválida
aceita, clock incompatível aceito, overflow ignorado e projeção sem deslocar
timestamps. Todos falham no ponto específico esperado, sem timeout.
As regressões passaram com **313 verificações de reset e 93 de operações
atômicas por relógio**. `2026-12-20-tcg-controllers-campaign.json` vincula
14 relatórios finais, drivers e oráculo por hash.

**Ainda não é um load completo:** CPU/common e ARM não são validados por
essa função. A fixture torna isso explícito, apresentando PC Thumb ímpar
com controladores válidos e conferindo que apenas esta camada aceita os
controladores, sem chamar o loader. Validação da CPU, coerência temporal
entre CPU/contadores/timers, aplicação sem efeitos externos e
rollback/atomicidade da restauração seguem
pendentes. A tabela LqCpuEngine, lifecycle, thread do Core e integração no
perfil continuam abertos, assim como o aceite das cinco velocidades com
áudio/DMA e múltiplas placas. Os EXE/DLL aceitos não foram alterados.

### Continuação: gramática dos payloads CPU/common e ARM do M4 (20/12/2026)

[M] `lq_tcg_arm_snapshot_cpu`, em `engine/cpu/tcg/arm_snapshot_cpu.c/.h`,
acrescenta um leitor limitado ao perfil Cortex-M4 deste produtor, depois
da pré-validação externa. Recusa outro modelo QOM, cpregs não vazios e
configuração MPU fora de 1–16 regiões. Lê CPU/common v1 e ARM v22 sem usar
loaders ou hooks de migração como validadores. Publica os campos decodificados
e cópias próprias das duas seções, somente depois de concluir a leitura.
Recusas preservam todo o output; sobreposição de entrada/output é recusada.
O buffer de entrada deve permanecer imutável durante a chamada.

A gramática exige nomes, versões, ordem e presença das subseções esperadas
para o modelo: VFP quando implementado, estado M, faultmask/primask,
CSSELR conforme a configuração nativa, SCR, segundo SP, estado FP do M
quando implementado, índice/tabelas PMSAv7 e estado da linha de IRQ.
Subseções de outros perfis, desconhecidas, duplicadas, deslocadas ou com
versão diferente não são delegadas a um dispatcher nativo. Os arrays usam
limites do modelo atual. O contador de cpregs precisa ser zero, antes de
qualquer interpretação de arrays variáveis. Campos base de A/R/A64 sem
uso no M4 precisam conservar o zero emitido por esse produtor, e os dois
timers genéricos não usados precisam estar desarmados.

As verificações selecionadas incluem PC par, SPs alinhados, máscara XPSR,
endereço do monitor exclusivo de 32 bits ou inválido, bits conhecidos de
interrupção, índices nativos conhecidos, campos de controle/máscaras do M,
número da exceção dentro do NVIC, CSSELR, RNR dentro da MPU e máscaras dos
três arrays MPU. Conferem também bits representáveis de FPSCR, alinhamento
de FPCAR e consistência entre IRQ HARD comum/linha ARM, power state, halt
reason e flag halted. Os 64 words VFP do formato nativo e seus registradores
auxiliares são preservados. Não há cópia da estrutura privada ARMCPU.

Evento e crash são cruzados com o cabeçalho e suas subseções opcionais:
valor um exige a subseção canônica com booleano um; zero conserva o default
e não aceita uma subseção extra. O índice de exceção ausente é -1.
Reconhecer um índice pendente não aprova executar seu serviço: política
de retomada e consistência agregada continuam pendentes.

[M] A fixture compara os campos com a CPU viva nos estados básico,
enriquecido, WFI e lockup. Também coloca DEBUG pendente apenas sob BQL,
serializa pelo produtor nativo, repõe o índice original e confere a
subseção opcional no leitor, sem executar esse serviço. As cópias das
seções precisam reproduzir todos os bytes. São testados todos os prefixos
estritos com envelope reenquadrado, nomes/versões, cpreg count, PC/SP/XPSR,
controle/índice MPU e exceção desconhecida. Ao final, o save reproduz os
bytes originais e os contadores de callbacks confirmam que a leitura não
executou save/load nativos.

O oráculo `snapshot_cpu_oracle.py` lê independentemente os binários e
compara cinco linhas de registradores/estado, incluindo DEBUG pendente.
Os quatro snapshots e as variantes assíncrona/de clock ficam preservados
nos relatórios. Os testes anteriores da estrutura externa e dos três
controladores continuam no mesmo probe.

[M] Passaram **7.149 casos da CPU e 144.645 verificações por relógio**,
legado e racional. Oito controles exclusivos da fixture detectam PC ímpar
aceito, RNR fora da MPU aceito, subseção desconhecida aceita e cópia dos
bytes corrompida. Todos falham no ponto específico esperado, sem timeout.
As regressões passam com **313 verificações de reset e 93 de operações
atômicas por relógio**. `2026-12-20-tcg-cpu-state-campaign.json` vincula
14 relatórios finais, drivers e os dois oráculos por hash.

**Ainda não é autorização para restaurar o conjunto.** Esse leitor não
valida os controladores: a fixture apresenta NVIC adulterado com CPU válida
e confirma que somente a leitura da CPU passa, sem chamar load. Permanecem
pendentes consistência CPU/NVIC, coerência temporal, política dos serviços
pendentes, aplicação sem efeitos externos e atomicidade/rollback do load.
Outros modelos não são aceitos por essa gramática. Tabela LqCpuEngine,
lifecycle, execução pela thread do Core e integração no perfil continuam
abertos. Os EXE/DLL aceitos e o escopo das cinco velocidades do sistema
inteiro, com áudio/DMA e múltiplas placas, não foram alterados.

### Captura dos relógios nativos antes da restauração — 20/12/2026

O snapshot v1 guarda apenas o tempo compartilhado em nanossegundos inteiros.
Isso não basta para restaurar o relógio de uma CPU: depois de WFI, seu
tempo próprio pode estar à frente do global, e os dois modos possuem
frações que não aparecem nessa projeção. Não se deve reconstruir o tempo
próprio pelo contador local multiplicado pela frequência atual, pois o
histórico pode conter mudanças de frequência.

`clock_capture.h` e `clock_capture.inc` acrescentam uma operação somente
de leitura à unidade completa `accel/tcg/icount-common.c`, vinculada ao
inventário aceito. A composição substitui esse objeto apenas no executável
de componente. Não copia a estrutura privada nem modifica EXE/DLL de produção.
A chamada exige a thread dona, BQL, CPU fora de execução, contadores
contabilizados, modo preciso e ausência de replay/especulação. Recusas
preservam a saída. Índice fora dos oito slots nativos é recusado, sem
substituí-lo pelo relógio global. O chamador mantém CPU/módulo vivos e
exclui escritores de frequência.

No modo legado, captura doubles próprios/global e período, sem arredondar
as frações. No racional, captura `now_ps`, fase, denominador e numerador
da razão efetiva de cada relógio. O getter nativo normaliza mudanças de
frequência em cópias locais e descarta a fase anterior conforme a política
existente; a captura não publica essas cópias. Também registra bias e a
projeção global em ns, com validação de faixa e overflow.

A fixture executa instruções reais, muda o período, entra em WFI, reseta
e provoca lockup. Na fase WFI, observa 188,50025 ns próprios e
126,00025 ns globais no legado; no racional, 188500 ps e 126000 ps.
O reset acorda a CPU e o processamento nativo externo publica o tempo
próprio anterior: na fase seguinte o global passa a 188 ns inteiros.
Uma expectativa inicial de 126 ns nessa fase estava incorreta; os dois
relatórios de desenvolvimento do legado permanecem como falhas.

A expectativa inicial racional também estava incorreta: o setter nativo
converte 1000,25 ps em frequência arredondada de 999750062 Hz, resultando
na razão 500000000000/499875031 ps, e não 4001/4 ps. Após uma instrução,
a fase é 124969000/499875031 ps. O relatório racional de desenvolvimento
preserva essa falha; a correção é na fixture e no oráculo independente.
Os controles adulteram tempo próprio, fração e preservação de saída.

[M] Passaram **101 verificações por modo**, com quatro fases e oráculo
independente dos valores nativos. Os seis controles falham nos pontos
esperados, sem timeout. As duas regressões dos snapshots passam com
**144.645 verificações por modo**, sobre o runtime original sem a composição
do objeto de captura. `2026-12-20-tcg-clock-capture-campaign.json` vincula
dez relatórios finais, inventário, aceite anterior e drivers por hash.
`2026-12-20-tcg-clock-capture-observation-index.json` registra os arquivos
congelados da primeira falha e os três relatórios de desenvolvimento.

Isso ainda não serializa os relógios nem implementa sua restauração.
Permanecem necessários metadados versionados, coerência CPU/NVIC/tempo,
política dos serviços pendentes e aplicação atômica do load. As velocidades
1,00x, 1,50x, 2,00x, 2,50x e 3,00x continuam sendo requisito do sistema
inteiro; variar o período nesta fixture não demonstra esse aceite.

### Snapshot v2: metadados dos relógios próprios e globais — 20/12/2026

O produtor e os leitores experimentais passam a usar versão **2** e
cabeçalho de **288 bytes**. Os campos anteriores ocupam os mesmos offsets;
o registro novo ocupa 160..287, antes das cinco seções nativas. Isso é
uma mudança explícita de formato. O leitor atual recusa v1; não inventa
tempo próprio nem frações ausentes nos arquivos históricos. Os relatórios
anteriores continuam documentando o formato que foi testado na ocasião.

`clock_wire.c/h` codificam um registro big endian de 128 bytes sem copiar
o layout C da amostra. Campos relativos ao início desse registro:

| Offset | Conteúdo |
| --- | --- |
| 0 | modo u32; quatro bytes reservados zero |
| 8 | bias em ns, i64 |
| 16 | projeção global absoluta em ns, i64 |
| 24, 32, 40 | bits IEEE binary64 do tempo próprio, global e período legados |
| 48, 56, 64, 72 | ps próprios, fase, denominador e numerador racionais |
| 80, 88, 96, 104 | os mesmos quatro campos do relógio global |
| 112 | dezesseis bytes reservados zero |

No modo legado, os oito campos racionais precisam ser zero. No racional,
os três words legados precisam ser zero, inclusive seus bits de sinal.
Fases são menores que seus denominadores; razões efetivas próprias e
globais precisam coincidir, conforme a normalização do getter nativo.
Double NaN/infinito, tempos negativos ou fora da faixa, período não
positivo, overflow do bias, campos reservados e modo desconhecido são
recusados. A projeção calculada do global precisa reproduzir o valor
armazenado. Codificador e decodificador preservam a saída nas recusas.

O save captura os relógios e gera o registro antes de serializar seções
nativas. O envelope decodifica para uma amostra própria em sua view,
confere a projeção com `saved_ns` e exige modo/razão compatíveis com o
runtime atual. Não restaura frequência nem publica relógios. O deslocamento
em ns dos leitores de controladores continua sendo apenas uma projeção
diagnóstica; não autoriza aplicar o conjunto e ignorar diferenças de fase.

As fixtures mantêm os testes anteriores de CPU, NVIC, SysTick e DWT.
Os casos de overflow dos dispositivos agora deslocam o epoch com um
registro de relógio internamente válido, para alcançar a validação do
dispositivo em vez de falhar antes no cabeçalho. Novos casos cobrem
reservados, projeções divergentes, bias extremo, fases, valores IEEE,
campos não usados e modos/razões incompatíveis. A fixture dos relógios
codifica e decodifica amostras reais nas quatro fases, incluindo a fração
produzida pela mudança de frequência, e confere todos os prefixos e
preservação da saída. `snapshot_clock_oracle.py` interpreta os registros
independentemente e os compara com as linhas nativas e snapshots brutos.

[M] `2026-12-20-tcg-snapshot-v2-campaign.json` vincula **20 relatórios**:
quatro positivos e dezesseis controles que falham no ponto esperado,
sem timeout. Em cada modo passaram **146.019 verificações do snapshot**,
incluindo 41.336 casos de envelope, 23.145 dos controladores e 7.149 da
CPU, além de **1.357 verificações da captura/serialização dos relógios**.
O oráculo confirma, após WFI, 250000 ps próprios e 187500 ps globais no
snapshot racional; na fixture de mudança de frequência, conserva a fase
124969000/499875031 ps. Os controles cobrem perda de tempo próprio/fração,
modo desconhecido aceito e saídas alteradas em recusas, com regressões de
overflow de dispositivos e cópias da CPU.

`2026-12-20-tcg-snapshot-v2-verification.json` confere os hashes dos
relatórios, fontes alteradas, objetos e executáveis de componente. Também
confirma **681 fontes e 720 includes do inventário aceito sem mudanças**,
assim como o EXE/DLL de produção e o Core. Isso não é uma promoção de
produção nem altera a contagem das pendências da auditoria de licenças.

Os drivers de campanha de snapshots passam a exigir `--inventory` junto
do aceite para compor o objeto de captura a partir da unidade original
exata. Essa composição continua restrita aos executáveis de componente.
O registro não conclui o load: faltam a restauração/rebase exata do relógio
próprio, coerência temporal e de IRQ agregada, política dos serviços
pendentes, aplicação sem efeitos externos e atomicidade/rollback. A tabela
LqCpuEngine, lifecycle, execução pela thread do Core e o aceite das cinco
velocidades do sistema inteiro continuam pendentes.

### Restauração do relógio próprio na fronteira nativa — 20/12/2026

`clock_restore.h`, `clock_translate.c` e `clock_restore.inc` acrescentam
translação pura e aplicação isolada do relógio próprio. A origem nova é
o global atual, preservando o deslocamento próprio menos global salvo.
O global, bias e razão atuais permanecem iguais. Ambos os registros passam
pelo validador do codec; modo/razão incompatíveis, projeção salva futura,
overflow, tempo negativo ou o sentinela NEVER são recusados. A saída do
planejamento puro permanece intacta em recusas e pode coincidir com uma
entrada. Isso não valida CPU/NVIC/controladores nem autoriza um load completo.

No racional, fase própria salva mais fase global atual menos fase global
salva é normalizada antes de conferir o tempo inteiro. Isso permite os
casos em que o transporte resgata -1 ps ou o empréstimo resgata um valor
inteiro que seria NEVER. Um resultado realmente negativo ou fora da faixa
continua recusado. A diferença temporal exata em ps/fase é preservada.

No legado, três valores binary64 podem perder uma fração pequena se somados
diretamente ou através de um `long double` cuja precisão varie por compilador.
A implementação nova acumula seus valores exatos em unidades de 2^-1074 ns,
usando dezoito words de 64 bits, suficientes para o domínio nativo abaixo
de 2^63 ns. Subtrai a origem antiga e arredonda uma vez para binary64,
ao mais próximo com empate para mantissa par. Trata subnormais, transporte
de arredondamento e cancelamento sem depender do modo de arredondamento
da FPU do host. Não reutiliza um layout privado ou algoritmo de soma nativo.

A aplicação é composta após `clock_capture.inc` na unidade completa de
icount vinculada ao inventário aceito. Exige a mesma dona/BQL, CPU fora de
execução, contadores contabilizados, modo preciso e ausência de replay e
especulação. O chamador exclui escritores de relógios e mantém CPU/módulo
vivos. Validação isolada não publica; aplicação escreve apenas o relógio
próprio e seu espelho diagnóstico legado, sob o seqlock nativo. Não muda
global/bias, contador bruto de instruções, orçamento, registradores ou
timers dos dispositivos. Não publica uma nova origem global nem acorda CPU.

A fixture de restauração usa as quatro fronteiras reais de execução,
mudança de frequência, WFI e lockup do probe de captura. Aplica e desfaz
alterações próprias antes de retomar instruções, confere validação sem
publicação, contextos recusados e saída do planejamento preservada. Nas
duas últimas fases também restaura a amostra realmente capturada na
primeira, transladada ao global atual, e a desfaz. Não é retomada completa
de um snapshot: os demais estados da CPU/dispositivos não são carregados.

O oráculo independente usa `Fraction` para conferir 139 vetores e os
registros das aplicações nativas, incluindo subnormais, cancelamento,
empates binary64, fases e extremos de faixa. O primeiro ensaio falhou
porque o último vetor usava bias negativo com tempo próprio zero, um
registro de entrada inválido. Essa observação permanece falsa e congelada
em `dist-clock-restore-invalid-vector-observation`; a correção modifica
apenas o vetor para entradas válidas cujo resultado absoluto é negativo.

Um segundo ensaio do controle que omite publicação falhou primeiro numa
entrada nula, pois o próprio controle também omitia as guardas. A fixture
foi corrigida para executar a validação nativa e omitir somente a aplicação.
O relatório falso e seu executável permanecem congelados em
`dist-clock-restore-drop-guard-observation`. O índice
`2026-12-20-tcg-clock-restore-observation-index.json` vincula as duas
observações por hash; nenhuma foi convertida em resultado positivo.

[M] A campanha `2026-12-20-tcg-clock-restore-campaign.json` vincula
**12 relatórios finais**, com **1.962 verificações por modo**, 139 vetores
conferidos exatamente, 24 recusas esperadas de faixa e duas restaurações
de amostras antigas reais. Oito controles detectam omissão de aplicação,
perda de fase/fração, aceitação de outra thread e alteração da saída numa
recusa, todos sem timeout. As regressões do snapshot v2 passam com
**146.019 verificações por modo**.

[M] `2026-12-20-tcg-clock-restore-translate-edges.json` reutiliza os objetos
puros verificados para testar os quatro modos de arredondamento do host.
Confere cancelamento subnormal, os dois desempates, transporte da mantissa,
arredondamento que alcançaria 2^63 ns, tempos salvos futuros nos dois modos
e recusa de modos diferentes. O teste conserva o modo do host em cada
chamada e repõe a configuração original ao terminar. Ele não aplica estado
nativo de CPU/dispositivos.

Passaram **105 verificações adicionais** nesse executável puro.
`2026-12-20-tcg-clock-restore-verification.json` confere os relatórios,
fontes/headers, objetos e executáveis, incluindo o vínculo desse ensaio
ao componente aceito na campanha. As 681 fontes e os 720 includes do
inventário anterior permanecem iguais, assim como EXE/DLL de produção e
Core. A composição de componente não promove uma nova build de produção
nem altera a contagem das pendências da auditoria de licenças.

Permanecem pendentes aplicação agregada e rollback do load, coerência de
CPU/NVIC/tempo e timers, política de serviços e IRQs pendentes, tabela
LqCpuEngine, lifecycle e integração no Core. A translação própria não
altera resolução/quantização dos timers nativos. O aceite das cinco
velocidades, áudio/DMA e múltiplas placas continua sendo do sistema inteiro.

### Estado conjunto e consistência da linha de IRQ — 20/12/2026

`arm_snapshot_state.c/.h` reúne as cópias próprias da CPU e dos controladores,
o relógio salvo e seu destino calculado para a origem global atual. Confere
vetores fixos/reservados, estados além do número de IRQs, bits de prioridade
não implementados e a coerência de HARD entre CPU e NVIC. Recusas preservam
a saída inteira; o resultado não mantém ponteiros para o arquivo recebido.
O input permanece imutável durante a chamada e não pode sobrepor a saída.

`arm_snapshot_irq.inc` é composto na unidade original completa
`hw/intc/armv7m_nvic.c`, vinculada ao inventário aceito. Não copia os
algoritmos privados de prioridade. Usa os helpers nativos em armazenamento
temporário zero, preenchendo somente os campos que eles leem. Não realiza
objetos QOM, chama VMState post-load, instala fiação, publica IRQs nem altera
a CPU viva. A guarda exige a dona/BQL e o perfil sem Security admitido;
AIRCR interno precisa manter o valor constante desse perfil. O objeto
original aceito permanece intacto; só o executável de componente usa a
composição para obter prioridade pendente/ativa/de execução e elegibilidade.

A linha do NVIC ignora BASEPRI/PRIMASK/FAULTMASK; as máscaras afetam se a
CPU pode atender à pendência. Confundir esses dois valores descartaria uma
IRQ legitimamente mantida alta enquanto mascarada. IPSR versus bits ativos
é diagnóstico, sem impor igualdade: SHCSR permite ao firmware marcar uma
exceção ativa ainda em Thread mode ou desativar a exceção cujo handler está
executando. O eventual retorno inválido deve conservar a semântica nativa,
em vez de fazer o leitor recusar estados produzidos por essas escritas.

A elegibilidade calculada é somente a decisão de prioridade do NVIC.
Não autoriza acordar uma CPU desligada ou sair de lockup; o estado de
energia e a política de retomada continuam sendo condições separadas.

Serviços pendentes são classificados em arquiteturais, assíncronos,
semihosting e fallback atômico. HALT/DEBUG/RESET do estado comum são
registrados separadamente. Isso não executa nem autoriza serviço algum,
inclusive semihosting. Reconhecimento de bytes válidos não substitui a
política de retomada necessária para um load público.

A fixture mantém os quatro estados originais e acrescenta variantes
arquivadas: entrada nativa de IRQ, preempção por IRQ de maior prioridade,
as duas situações de SHCSR/IPSR, quatro serviços pendentes e os oito
valores de PRIGROUP com prioridades e máscaras diferentes. As entradas
de exceção usam o helper real, vetores e pilhas em SRAM controlada, sem
executar instruções adicionais do guest. A SRAM de teste é reposta. Há
seis roundtrips diagnósticos confiáveis ao todo, contados explicitamente;
esses loads da própria fixture não são a implementação pública do load.

`snapshot_state_oracle.py` interpreta os arquivos independentemente,
compara os resumos de IRQ e usa o oráculo de translação de relógios para
conferir o destino. Os testes também apresentam um HARD alterado em ambas
as seções da CPU: os leitores isolados passam, mas a leitura conjunta
precisa recusar a divergência com o NVIC. Cobrem vetores reservados,
prioridades, enabled fixos, payloads de CPU/controladores, contextos,
preservação de saída e independência das cópias retornadas.

[M] `2026-12-20-tcg-snapshot-state-campaign.json` vincula **12 relatórios**:
quatro positivos e oito controles detectados no ponto esperado, sem timeout.
Passaram **149.740 verificações por relógio**, incluindo **1.680 casos
conjuntos**, 21 resumos conferidos pelo oráculo e 16 variantes adicionais
arquivadas por modo. Os controles cobrem HARD divergente, vetor reservado,
classificação de semihosting perdida e saída alterada numa recusa. As
regressões de restauração do relógio próprio passam em **1.962 verificações
por modo**. As três entradas nativas de exceção e os roundtrips adicionais
não acrescentam instruções do guest ao contador bruto: o total continua cinco.

`2026-12-20-tcg-snapshot-state-verification.json` vincula relatórios,
fontes/headers, objetos, executáveis e a origem exata da composição NVIC.
Confirma que as 681 fontes e os 720 includes do inventário aceito, assim
como EXE/DLL de produção e Core, permanecem inalterados. Isso não muda
a classificação das pendências de licença nem significa bibliotecas
reescritas ou aceite do backend completo.

Ainda faltam coerência temporal completa, resolução/fase dos timers,
coordenação dos níveis externos com a placa, política de serviços da
retomada, aplicação agregada e rollback. A função nova não publica o
relógio calculado nem aplica CPU/NVIC/SysTick/DWT. Tabela LqCpuEngine,
lifecycle, execução pela thread do Core e aceite das cinco velocidades
do sistema inteiro continuam pendentes; não há promoção de produção.

### Causalidade temporal e planejamento de deadlines em ps — 20/12/2026

`arm_snapshot_temporal.c/.h` acrescenta validação temporal à leitura conjunta.
O limite causal usa o maior entre tempo próprio e global salvos, incluindo
bias: um acesso MMIO pode registrar DWT à frente do global compartilhado.
`since_ns` do DWT e `last_event` do SysTick não podem ultrapassar esse limite.
Os timestamps originais são recuperados antes da translação inteira em ns.

No SysTick ativo, o intervalo precisa corresponder à duração inteira nativa
de `max(delta, 1)` ou `delta + 1` períodos 32.32-ns. Essas são as formas
produzidas pela política SysTick em icount preciso, incluindo espera de um
período antes do reload e o período adicional do wrap. Não se exige
`delta <= limit`: escrever RVR muda o próximo reload sem reiniciar a
contagem atual. RVR zero pode coexistir temporariamente com um timer ativo.
Timers desabilitados podem guardar um intervalo de uma frequência anterior;
esse intervalo não é validado contra o período atual, pois não está na fila.

`lq_tcg_clock_deadline` calcula a borda de agendamento no domínio bruto
do relógio atual, em ps do Core. O cálculo usa a origem global completa,
incluindo frações, antes de arredondar para cima à resolução inteira de ps.
O caso real de origem 125 ns para 187,5 ns transforma a expiração 187 ns
em **249500 ps**, e não 249000 ps. A flag `exact_ns_origin` informa se
o deslocamento inteiro em ns conserva a fase; se for falsa, os campos
projetados em ns dos controladores não autorizam aplicação direta.

No racional, a translação trata ps e fase, inclusive empréstimo perto do
limite do domínio. No legado, o acumulador binário exato também recebe a
parte inteira do deadline. A multiplicação por 1000 usa dígitos de 32 bits,
preservando subnormais e bits baixos até o teto final. Não depende de soma
em double ou da precisão de long double. A borda precisa caber abaixo de
`LQ_TIME_NEVER` do Core; overflow ou teto que alcance o sentinela retorna
erro, sem alterar a saída.

Uma expiração já vencida é aceita e planejada para a borda atual; o estado
histórico necessário ao callback continua separado. Não há despacho,
callback, publicação de relógio ou alteração da fila. O protótipo exige
origem global não futura também na parte fracionária, além do floor em ns.
Isso não constitui aceite final de uma política completa de load do sistema.

A fixture adiciona cinco arquivos explicitamente **sintéticos**, derivados
dos snapshots: DWT à frente do global mas dentro do tempo próprio, delta
maior que o novo RVR, RVR zero ainda ativo, intervalo antigo de timer
desabilitado e expiração vencida. Também confere o rebase do snapshot rico
original na origem posterior real. Casos inválidos passam no leitor isolado
de controladores e precisam falhar no conjunto, preservando a saída.
`snapshot_temporal_oracle.py` usa Fraction independentemente para conferir
causalidade, intervalos e bordas.

[M] `2026-12-20-tcg-temporal-campaign.json` vincula **14 relatórios**:
quatro positivos e dez controles detectados, sem timeout. Passaram
**149.812 verificações por modo**, com dez planos temporais conferidos e
cinco variantes sintéticas arquivadas por relógio. Os controles cobrem
causalidade, intervalo, perda da origem fracionária e saída modificada.
A preservação de saída da leitura conjunta também foi repetida, e as
regressões do relógio próprio passam em **1.962 verificações por modo**.

[M] `2026-12-20-tcg-temporal-deadline-edges.json` registra **213 verificações**
nos quatro modos de arredondamento do host, incluindo nove casos adicionais
de deadline em cada modo. Cobrem borda fracionária, evento vencido,
subnormal que altera o teto em ps, origem futura dentro do mesmo ns,
limites do Core e empréstimo que resgata uma borda próxima de NEVER.
`2026-12-20-tcg-temporal-verification.json` confere os vínculos de fontes,
headers, objetos e executáveis. As 681 fontes, os 720 includes do inventário
aceito e os EXE/DLL/Core de produção permanecem iguais; não houve promoção
de produção nem alteração da contagem das pendências de licença.

Continuam pendentes aplicação dos timers com a origem fracionária,
preservação completa de contagem/fase na retomada, coordenação dos eventos
externos da placa, serviços pendentes e atomicidade/rollback do load. As
bibliotecas de produção, tabela pública TCG, lifecycle e integração na
thread do Core não foram promovidos por esse planejamento. O requisito
das cinco velocidades de todo o sistema permanece aberto.

### Continuação: timers nativos conduzidos pela fila própria do Core (20/12/2026)

[C] `engine/cpu/tcg/ptimer_core.h/.inc` acrescentam uma ligação experimental
entre o ptimer nativo e `LqEvents`. A composição usa o arquivo inteiro
`hw/core/ptimer.c` conferido com o inventário aceito, sem duplicar seu layout
privado ou algoritmo de contagem. As operações de relógio, agendamento,
cancelamento e liberação passam pela ligação enquanto o timer está associado.
O bind remove a expiração da fila nativa somente depois de reservar capacidade
e agendar com sucesso na fila própria. Assim existe uma única fonte de disparo.

[C] A fila própria passa a reservar uma posição para fontes persistentes,
inclusive quando desabilitadas ou temporariamente retiradas durante o callback.
A reserva não cria eventos nem modifica a próxima borda. Uma falha de conversão
ou ordenação interrompe o processamento após o callback atual, mantendo o tempo
nesse instante e os eventos posteriores pendentes. A ligação exige BQL e uma
única thread proprietária; não acrescenta sincronização entre proprietários.

[C] Enquanto associado, o timer recusa o save/load VMState antigo, cujo formato
não representa a propriedade nem o mapeamento de tempo. Fora da ligação, os
campos e o formato de 53 bytes continuam disponíveis. Unbind é uma parada
explícita via ptimer_stop e libera a reserva; não representa pausa transparente.
Pausa do sistema deve manter a ligação e suspender o avanço da fila.

[M] A campanha `2026-12-20-tcg-ptimer-core-campaign.json` registra os ensaios
nativos com fonte virtual controlada. Os modos legacy e rational passam em
156 verificações cada: periodicidade, frequência fracionária de 3 MHz,
one-shot, stop/run, liberação de timer ativo, recusas de bind por capacidade,
estouro da sequência e erro de mapeamento, recusa do VMState associado e
interrupção da fila sem consumir o próximo evento. A borda de meio nanossegundo
é preservada em ps. Controles negativos introduzem perda de 1 ps e manutenção
da expiração na fila nativa, exigindo sua detecção. Os 23 testes CTest do engine
também passaram, incluindo reservas durante callbacks recorrentes.

Estes testes não executam instruções da CPU: os callbacks são nativos, mas o
relógio é controlado pelo ensaio. Ainda faltam conectar os timers da placa e a
execução real da CPU à fila, preservar toda a fase no load, instalar a tabela
pública TCG, completar o ciclo de vida e promover a integração na thread do
Core. A seleção de 1,00x a 3,00x permanece requisito transversal; esta campanha
não comprova velocidade efetiva do sistema inteiro nem reduz as 247 pendências
da auditoria de licenças. As bibliotecas de produção não foram promovidas.

### Continuação: SysTick real e NVIC conduzidos pela fila própria (20/12/2026)

[C] `engine/cpu/tcg/arm_systick.c/.h` ligam o ptimer do SysTick não seguro
do ARMv7-M Main não-v8 à fila fornecida pelo chamador. Bind/unbind exigem a
thread proprietária da CPU, BQL, CPU fora de execução, icount preciso e ausência
de replay. A hierarquia CPU/ARMv7M/NVIC/SysTick deve estar realizada e fora de
reset. A recusa preserva a ligação e a fila; a associação mantém os objetos e
seus tempos sob responsabilidade do chamador. Unbind para o timer; não deve
ser usado para implementar pausa transparente do sistema.

[M] `tcg-systick-core-test.c` exerce o dispositivo real do STM32F405, seus
registradores MMIO e a ligação real ao NVIC, na thread proprietária. A campanha
`2026-12-20-tcg-systick-core-campaign.json` cobre cinco cenários nos modos
legacy e rational: operação periódica, RVR alterado para zero com contagem
em curso, COUNTFLAG sem TICKINT, escrita de RVR durante contagem não zero e
reset, e transferência de uma expiração já ativa da fila nativa para a própria.
Também verifica recusa em thread estrangeira e fora de BQL, limpeza de
PENDST pelo ICSR, linha HARD, liberação da reserva e ausência de disparo pela
fila antiga. Passaram 252 verificações por modo. Dois controles por modo
introduzem deslocamento de 1 ps e retenção indevida da expiração nativa.

[M] Um oráculo de horários independente no driver compara as cinco linhas:
recarga inicial em 62.000 ps, primeira IRQ em 249.000 ps e próxima borda em
499.000 ps relativamente à origem, com NEVER quando RVR zero desativa o
timer. O ensaio confere o clock real de 16 MHz do dispositivo e mantém o
deslocamento de origem de 500 ps. A primeira borda apenas recarrega CVR;
COUNTFLAG/IRQ surgem na borda posterior de decremento a zero.

Os horários acima reproduzem a quantização existente do ptimer em ns. A
ligação não recupera as frações que o algoritmo nativo já descartou; não é
aceite de precisão física ou de preservação completa de fase no load. O
relógio do ensaio é controlado e nenhuma instrução de firmware é executada,
embora os callbacks, os dispositivos e o NVIC sejam reais. Ainda faltam
conduzir a execução real da CPU e os demais timers/periféricos pela fila,
instalar a tabela pública, integrar a thread do Core e completar ciclo de
vida, save/load e aceite das cinco velocidades do sistema inteiro.

Os registros `*-observation-index.json` desta campanha preservam três
expectativas iniciais incorretas do ensaio, com relatórios negativos e cópias
dos executáveis/fontes: IRQ suposta na recarga inicial, leitura de CVR suposta
invariável ao mudar RVR na apresentação especial de wrap do ptimer, e
CLKSOURCE suposto sempre 1 no reset. O teste corrigido considera a semântica
nativa e a presença do refclk; esses registros não contam como aceite.
As bibliotecas de produção e a contagem da auditoria permanecem inalteradas.

### Continuação: firmware real e horizontes da fila própria (20/12/2026)

[C] `engine/cpu/tcg/arm_events.c/.h` compõem o runner ARM com `LqEvents` e
um relógio racional do modelo. A operação exige o proprietário da CPU, fora
de BQL, dentro do par nativo prepare/process. Despacha eventos vencidos sob
BQL, limita a fatia pela próxima borda e despacha os eventos até o fim do
trabalho executado. Preserva os timestamps e a ordem da fila. Expirações
internas a uma unidade do modelo são entregues ao concluir a instrução:
isso explicita a granularidade atômica do icount, sem afirmar precisão de
ciclos físicos do Cortex-M4.

[C] A ligação de ptimer recebe uma notificação opcional após agendamento ou
cancelamento. Quando o guest programa um timer durante a execução, o host
pode pedir saída da fatia para recalcular seu horizonte. Sem isso, um timer
criado por MMIO poderia ficar vencido durante uma fatia previamente longa.
A notificação não pode destruir/reassociar o timer nem executar a fila.
O processamento de eventos continua entre fatias, na thread proprietária.

[C] A resposta explicita quantidade de callbacks, limite concedido, existência
de chamada ao runner, estado da fila e esgotamento do tempo/contador. Recusa inicial
preserva saída e estado. STOPPED/LIMIT podem ocorrer depois de efeitos de
callbacks e devem ser resolvidos pelo chamador. Serviços nativos desconhecidos
continuam explícitos, com eventos posteriores pendentes. O chamador mantém
o relógio e a taxa do modelo consistentes com a CPU nativa e exclui escritores
concorrentes; o componente não cria um backend completo nem aplica pacing.

[M] `tcg-arm-events-test.c` executa firmware Thumb real que escreve RVR/CVR/CSR
do SysTick por MMIO, mantém um loop e atende SysTick com entrada/retorno de
exceção reais do NVIC. A campanha `2026-12-20-tcg-arm-events-campaign.json`
confere **64 unidades/instruções**, **14 execuções do handler**, **15 voltas
do loop** e **15 eventos de timer**, nos modos legacy e rational. O firmware
gera uma notificação de saída ao ativar o timer. A captura independente do
relógio próprio nativo concorda com o relógio do modelo após cada fatia;
nenhum wrapper substitui a fonte virtual de tempo nesses ensaios.

[M] O oráculo Python compara cada evento à borda de conclusão correspondente:
recarga em 437.000 ps entregue em 437.500 ps e primeira IRQ em 624.000 ps
entregue em 625.000 ps, seguida de intervalos de 250.000 ps. A diferença entre
timestamp do evento e conclusão fica abaixo de uma unidade de 62.500 ps.
Os controles negativos retiram a notificação ou acrescentam uma unidade ao
orçamento; ambos devem ser detectados. Cada modo passa em 191 verificações,
incluindo recusa com saída preservada, limite de callbacks, parada solicitada,
esgotamento de contador e de tempo sem executar instruções indevidas.
As regressões de ptimer e SysTick real também são recompiladas nos dois modos.

O ensaio cobre somente o modelo de uma unidade por instrução, a 16 MHz,
sem warp de WFI. O ptimer conserva sua quantização nativa em ns; o componente
não recupera fase perdida nem resolve load, mudança dinâmica de taxa ou
política completa de serviços pendentes. Permanecem pendentes integração
na thread do Core, tabela pública TCG, demais timers/periféricos, memória e
ciclo de vida completos, save/load e aceite do sistema inteiro nos cinco
fatores de velocidade. Nenhuma biblioteca de produção foi promovida.

### Continuação: WFI, avanço ocioso e timestamps MMIO após retomada (20/12/2026)

[C] `engine/cpu/tcg/arm_idle.c/.h` conduzem uma CPU ARM adormecida até o
próximo instante da fila própria. A CPU deve estar em PSCI_ON, no proprietário,
sob BQL e entre fatias. Sem evento futuro não há salto; trabalho nativo já
pendente pede retomada sem salto. O evento mantém seu timestamp, enquanto o
relógio próprio da CPU avança à primeira borda do seu ciclo que o alcança.
Os ciclos locais de `LqTcgHostIo` incluem a espera, preservando a época dos
acessos MMIO seguintes; o contador bruto de instruções e o orçamento preparado
nativo não recebem essa espera como trabalho executado.

[C] `clock_idle.h/.inc`, compostos com o arquivo inteiro aceito de icount,
validam e publicam o novo relógio próprio e o global sob o seqlock nativo.
Não alteram bias, estado de halt, allowance nem contadores de atividade.
O relógio global alcança o evento, sem ultrapassar a fronteira de outra CPU
ativa. Uma expiração ainda pertencente à fila nativa até esse alvo recusa o
salto com EAGAIN; ela precisa ser atendida/transferida primeiro. O alvo próprio
deve ser exatamente a primeira borda, impedindo acrescentar ciclos indevidos.
O modo racional conserva a representação de taxa capturada da CPU. O legado
recusa instantes não representáveis exatamente em binary64 ns, sem arredondar
silenciosamente. Validação sem aplicação não publica relógios.

Essas operações pressupõem exclusão de escritores de estado/IRQ, taxa,
relógios, topologia e timers virtuais nativos durante a transação. BQL e o
proprietário são necessários; não substituem a barreira de admissão ainda
pendente para o backend completo. A proteção de fronteira entre CPUs está no
código, mas esta campanha de placa única não constitui aceite de vários MCUs.

[M] `tcg-arm-idle-test.c` executa firmware real que programa o SysTick, usa
WFI, atende a exceção e lê uma região MMIO do host após despertar. O oráculo
independente `arm_idle_oracle.py` simula a sequência discreta de instruções,
pendências e bordas. Para 32 instruções, o estado esperado tem **35 ciclos
virtuais, três de espera**, sete incrementos no handler, três voltas do trecho
de trabalho e oito eventos do timer. O orçamento termina na sétima entrada do
handler, ainda com IPSR 15; não se exige retorno de uma exceção inacabada.

Os três acessos MMIO têm índices de ciclo 13, 21 e 29, enquanto os contadores
de instruções são 11, 19 e 27. O relógio nativo durante o acesso concorda com
o timestamp do ciclo incluindo a espera. A captura independente do relógio
próprio nativo também concorda com o modelo antes/depois dos saltos e fatias.
Na espera, o primeiro SysTick pendente em 624.000 ps acorda a CPU na borda de
625.000 ps sem instruções adicionais; global e fila conservam o instante do
evento. Quatro passagens por WFI incluem casos com IRQ já pendente na borda.

[M] `2026-12-20-tcg-arm-idle-campaign.json` compara estado, eventos e MMIO nos
modos legacy e rational. Os controles omitem a publicação nativa ou tentam
acrescentar um ciclo ao salto. As recusas exercitam alvo atrasado, época
divergente, global regressivo, borda excedente e timer nativo anterior, com
saída preservada, além de fila vazia e limite zero sem salto indevido.
Passaram 168 verificações no legado e 167 no racional, com estado, oito linhas
de timer e três de MMIO conferidos por modo. Os quatro controles foram
detectados sem timeout; o alvo excedente é recusado antes da publicação.

`2026-12-20-tcg-arm-idle-observation-index.json` preserva o primeiro ensaio
negativo do bloqueio por timer nativo: usar timer_mod na preparação acionava
o próprio warp nativo com sleep=off. A preparação corrigida usa a inserção
nativa sem notificação para isolar a recusa; o algoritmo sob teste não foi
substituído por um relógio controlado. O registro negativo não é aceite.

Continuam pendentes integração na thread do Core e tabela pública, barreiras
de ciclo de vida, todos os demais timers/periféricos, política completa de
serviços, save/load e troca de taxa, além de múltiplas placas e aceite das
cinco velocidades. O modelo permanece atômico por instrução e o ptimer mantém
a quantização em ns. Nenhuma biblioteca de produção foi promovida e nenhuma
pendência da auditoria de licenças foi baixada por este componente.

### Continuação: admissão de callbacks de despertar no host do Core (20/12/2026)

[C] O caminho real de `QemuProcessManager::Inproc` deixa de publicar `Shared*`
como opaque do callback da DLL. `InprocWakeTarget.hpp` fornece um destino
separado, sem referência à sessão. Cada sinal admitido protege o HANDLE até
terminar SetEvent. Fechar a admissão impede novos sinais, aguarda os já
admitidos até o deadline de stop e só então permite liberar o HANDLE e a
reserva da instância. Timeout conserva a possibilidade de nova tentativa.
Se a operação admitida terminar após um timeout, ela pode fechar o próprio
HANDLE já retirado, sem depender da sobrevivência de Inproc ou Shared.

[C] O módulo legado permanece carregado e pode conservar callback/opaque.
Por isso um destino publicado permanece válido enquanto esses módulos estão
retidos, mesmo depois da destruição da sessão. Após fechamento ele apenas
recusa chamadas: não mantém Shared nem HANDLE aberto, e não sinaliza uma
instância substituta. Essa pequena retenção por módulo é explícita; liberar
o destino exige prova futura de drenagem dos produtores/descarregamento.
Não se acrescentou FreeLibrary nem se aprovou teardown completo.

[M] `test_inproc_wake_lifecycle.py` compara o componente atual ao mesmo
componente anterior, congelado no commit `ba735e430`, usando a mesma DLL
controlada e o mesmo teste. Uma interposição exclusiva do teste segura um
SetEvent real já admitido; o restante do código é o arquivo do Core inteiro.
O teste exige timeout de stop sem ultrapassar seu prazo, rejeição imediata
de nova chamada durante a drenagem, nova tentativa bem-sucedida e 30 mil
callbacks tardios. Inclui chamadas após destruição da sessão e uma nova
instância cujo evento funciona, mas não recebe o callback antigo.

O componente atual passa. O anterior passa pelos testes de término nativo e
trabalho do proprietário durante I/O, mas falha especificamente porque stop
declara sucesso antes de drenar o despertar admitido. O ensaio libera suas
esperas antes de encerrar o produtor negativo, sem usar HANDLE já fechado.
Os testes genéricos de processo, ambiente, caminhos e stop/retry continuam
no mesmo executável. Evidência em `2026-12-20-inproc-wake-lifecycle.json`.

Esta barreira cobre o callback de despertar do host. Ainda faltam as barreiras
gerais de request_exit, DMA e demais produtores, ciclo de vida completo de
CPU/fibra/memória, integração do novo runner na thread do Core e a tabela
pública. A fonte do Core foi corrigida e compilada no componente; os EXE/DLL
de produção aceitos não foram promovidos por este ensaio controlado. A
campanha não é aceite do QEMU real completo nem dos fatores de 1,00x a 3,00x,
e não altera as pendências da auditoria de licenças.

### Continuação: Core sem interposição com a DLL real (20/12/2026)

[M] O alvo normal `lasecsimul-core` foi compilado com OutDir/TargetName
alternativos, preservando o executável de produção. Apenas
`QemuProcessManager.obj` mudou em relação aos objetos anteriores; o Core
experimental liga os demais objetos existentes. Seus símbolos confirmam
referência ao SetEvent real e ausência de `LqInprocTestSetEvent`: a corrida
controlada anterior não substitui a validação deste caminho sem interposição.

[M] `test_inproc_wake_native.py` executa esse Core com a DLL/EXE QEMU aceitos,
em três configurações: encerramento padrão legado, limpeza negociada completa
com relógio racional, e recusa da negociação quando falta o pré-requisito de
I/O. Cada configuração cobre seis recargas, instância ainda sem execução de
firmware e parada final com a sessão pausada. Passaram **26, 135 e 102
verificações**, respectivamente, totalizando **24 threads principais juntadas
e 22 fibras criadas/finalizadas**, com término no mesmo proprietário que as
criou em cada processo do Core.

A configuração negociada confirma em oito instâncias a ordem proprietário
estacionado → serviços de I/O limpos → saída da fibra → detach sincronizado,
além do retorno de pedidos síncronos de I/O nas duas fases. RCU, recursos
TCG/contexto e seus selftests são conferidos quando solicitados. Sem limpeza
de I/O habilitada, nenhuma instância entra indevidamente na fase estacionada.
Os relatórios `2026-12-20-inproc-wake-native-*.json` conservam comandos,
ambiente, identidades dos binários e os marcadores observados.

[C, M] A fixture de ciclo de vida ganhou a opção explícita
`--expect-owner-cleanup 1`. Só nessa opção exige uma fibra de proprietário
mesmo antes de executar o guest, e exige a ordem negociada acima. As regras
anteriores continuam valendo sem a opção, incluindo saída do proprietário
antes da limpeza de I/O e ausência de fibra para CPU nunca executada. A
primeira tentativa negociada falhava por aplicar essas regras antigas ao
protocolo de duas fases; fontes, binário e relatórios foram preservados em
`2026-12-20-inproc-wake-native-observation-index.json`. A correção acrescenta
checagens de negociação, sem aprovar automaticamente um fallback.

Esta campanha confirma compatibilidade real do host corrigido com os três
caminhos de encerramento. A corrida de callback admitido continua sendo
forçada no teste controlado separado. Não se afirma que a DLL real provocou
essa corrida, nem que todos os produtores foram drenados para FreeLibrary.
O Core experimental não foi promovido e os EXE/DLL/Core de produção aceitos
permanecem iguais. A tabela pública TCG, a fila/runner novo na thread do Core,
teardown completo, save/load e aceite das cinco velocidades continuam abertos.

### Continuação: runner e SysTick na fibra real do Core (20/12/2026)

[C, M] `module_runner.c` instala, por opção explícita
`LASECSIMUL_LQEMU_OWNED_RUNNER=1`, o runner ARM e uma fila de eventos do
Core na fibra proprietária da DLL. O caminho exige uma CPU ARMv7-M Main
não v8, icount preciso e relógio racional. O padrão continua desabilitado.
O dispositivo SysTick real usa o ptimer ligado à fila própria; um timer
sentinela integra seu próximo prazo à ordenação dos timers nativos. Os
demais dispositivos e o protocolo de lockstep continuam retidos.

O despacho combina prazos nativos e próprios, preservando a precedência
dos eventos anteriores ao callback nativo. WFI avança até o primeiro prazo
permitido, sem contar instruções inexistentes. O relógio publicado após
execução vem da amostra racional nativa, inclusive quando o firmware troca
a frequência durante a fatia. Não se publica como tempo já concluído o
próximo ciclo especulativo de uma CPU ainda adormecida.

[M] As primeiras tentativas abortavam na verificação de proprietário do
ptimer: a thread principal de I/O tinha a BQL, mas não era a dona da CPU.
Os relatórios `2026-12-20-owned-runner-{first,owner,foreign}-observation-index.json`
preservam as observações e identificam as fontes/binários anteriores. A
correção encaminha operações completas de leitura, escrita, reset e mudança
de clock do SysTick por `run_on_cpu`, com retorno síncrono. A transação não
é dividida e a exigência original de proprietário permanece ativa.

[C, M] `build_owned_runner.py` compõe uma DLL em diretório novo usando os
objetos do inventário aceito, com quatro unidades substituídas e uma unidade
de timers que precede o membro correspondente do arquivo estático. O mapa
de ligação confirma que esse membro antigo não entrou junto. O relatório
registra fontes, objetos, compilador, comandos, mapa e dependências. Os
objetos e binários da base são conferidos antes e depois da composição.

`test_owned_runner.py` compara a mesma DLL com a opção desligada e ligada,
usando o Core experimental sem interposição. São seis recargas e uma última
execução seguida de parada pausada, além da instância sem execução de guest.
A fixture confere os 64 autotestes do firmware em cada uma das sete execuções,
incluindo SysTick, WFI, IRQ, UART, timers, SPI, I2C e ADC/DMA. No modo próprio,
exige sete pares attach/detach na mesma thread da fibra, trabalho/instruções,
eventos, idle, callbacks nativos, mudanças de taxa e encaminhamento de I/O
efetivamente observados. Cada detach exige zero vínculos e ocorre antes da
finalização da fibra. Os protocolos negociados de limpeza continuam exigidos.

As regressões dos componentes de eventos e idle passaram nos relógios legado
e racional: **191/191** e **168/167** verificações, respectivamente. As provas
ficam em `2026-12-20-owned-runner-regression-*.json`. As campanhas intermediárias
e seus logs permanecem históricos; a campanha final usa
`2026-12-20-owned-runner-build-final.json` e `2026-12-20-owned-runner-final-*.json`.
A campanha final passou **590 verificações em cada modo**, com 448 resultados
de autotestes de firmware por modo (64 × 7), e 16 threads principais/fibras
encerradas no conjunto. A DLL experimental final tem SHA-256
`de2e6da6c4b7c1e4ef615cb68ed406b269c3ae2cb4cdcc0d8eacffe67c9aae2b`.

Esta instalação experimental cobre uma parte antes ausente da integração
runner/fila na thread do Core. Ainda faltam a tabela pública `LqCpuEngine`,
teardown completo de CPU/memória/produtores, save/load completo, integração
das demais fontes de eventos e aceite sistêmico. Os fatores **1,00x, 1,50x,
2,00x, 2,50x e 3,00x** continuam requisitos do produto para toda a linha de
tempo virtual; estes testes não comprovam seu desempenho nem equivalência
temporal completa. Os binários de produção não foram promovidos. A auditoria
permanece em **1.154 arquivos sem pendência e 247 pendentes**, sem representar
bibliotecas reescritas ou conclusão da migração de licenças.

### Continuação: cinco velocidades e sinais com o runner instalado (20/12/2026)

[C, M] `stm32-speed-signals.mjs` muda os cinco fatores na mesma CPU em
execução, sem recarregar o firmware entre fatores. Usa o circuito STM32
completo da fixture de placas e exige seus 64 autotestes antes das medidas.
`waveTest()` agora devolve as medidas já usadas nas verificações existentes,
sem mudar seus limites. São intervalos virtuais observados no analisador:
SysTick no pino, bit UART e PWM complementar, incluindo tempo morto.

`test_owned_speed.py` executou seis casos com a mesma DLL experimental
`de2e6da6…`: sinais, ocioso e IRQ a 100 kHz, cada um com runner desligado e
ligado. Os casos de ritmo medem cada fator durante três segundos, após um
segundo de aquecimento, e conferem pausa/retomada e os dois relógios.
O driver confirma também attach/detach da fila própria na dona da fibra e
zero vínculos ao encerrar. A base aceita e o Core de produção foram
conferidos antes e depois, sem promoção de binários.

Taxas alcançadas circuito/MCU [M], na ordem solicitada
**1,00 / 1,50 / 2,00 / 2,50 / 3,00**:

| Caminho/carga | Taxas medidas, arredondadas |
|---|---|
| anterior, ocioso | 1,001 / 1,500 / 2,001 / 2,500 / 3,001 |
| próprio, ocioso | 1,000 / 1,499 / 2,001 / 2,500 / 2,998 |
| anterior, IRQ 100 kHz | 1,001 / 1,499 / 1,604 / 1,684 / 1,613 |
| próprio, IRQ 100 kHz | 0,982 / 1,112 / 1,094 / 1,133 / 1,112 |

Os dois relógios concordam dentro da resolução das amostras, cujos valores
separados ficam nos JSON. Ocioso sustentou os cinco fatores na tolerância
de 5%. **IRQ 100 kHz não sustentou 3,00x em nenhum caminho e o novo runner
regrediu em desempenho nessa carga.** Não se aprovou capacidade com base
no fator configurado nem se usou dilatação das instruções para alcançá-lo.
Faltam perfil de custo e correção dessa regressão, com nova medição.

[M] Todos os seis casos passaram suas verificações funcionais. As medianas
dos sinais ficaram constantes entre os cinco fatores dentro de cada modo:
UART **8.678 ns**, PWM **100.000 ns**, trecho alto **24.404 ns** e tempos
mortos **596/596 ns**. Porém, o SysTick ficou em **999.999 ns no anterior**
e **1.000.000 ns no próprio**. Isso passa nas tolerâncias originais da placa,
mas **falha na nova comparação de igualdade exata entre os caminhos**.
A causa dessa diferença de 1 ns ainda não foi demonstrada; não é legítimo
atribui-la a arredondamento apenas por sua magnitude. A campanha agregada
permanece com `passed=false`, preservando esse resultado.

Evidências: `2026-12-20-owned-speed-{0,1}-{signals,idle,irq100k}.json` e
`2026-12-20-owned-speed-campaign.json`. `2026-12-20-owned-speed-analysis-final.json`
aplica o analisador atual aos seis relatórios imutáveis, conferindo seus
hashes, sem declarar nova execução: `factorIntervalsStable=true`,
`signalIntervalsEqual=false`. A primeira chamada do benchmark apontou um
nome de firmware inexistente e falhou antes de executar a CPU; seu relatório
também foi conservado, separado da execução com `ocioso.elf` real.

Esta campanha amplia a evidência do requisito de velocidade, mas não fecha
seu aceite: compara algumas estatísticas de intervalos, não a sequência
completa de eventos/entradas em tempo virtual. Áudio, DMA contínuo e várias
placas ainda precisam de campanhas próprias. A tabela pública, save/load,
lifecycle e migração das dependências continuam pendentes; a contagem de
licenças permanece 1.154 sem pendência e 247 pendentes.

### Continuação: custo das fatias e fase do WFI identificados (20/12/2026)

[C, M] O diagnóstico optativo `LASECSIMUL_LQEMU_OWNED_PROFILE=1` soma tempos
do runner, executor TCG, idle, despacho e capturas, usando o relógio monotônico
do host. São categorias inclusivas/sobrepostas, não parcelas somáveis nem
medida sem instrumentação. Em IRQ100k, uma observação teve 2.303.827 fatias:
9,099 s dentro do runner, dos quais 4,672 s dentro do executor TCG; o idle
somou 1,664 s. O perfil confirmou custo relevante fora do executor, sem
atribuir todo esse custo a uma única função. Evidência em
`2026-12-20-owned-diagnostic-1-profile.json`.

[C] Cada fatia calculava seu limite representável usando um prazo próximo
de INT64_MAX, mesmo com um orçamento curto já preparado. Isso acionava a
divisão longa do relógio racional. `event_budget.h` agora primeiro verifica
se a borda do orçamento candidato cabe; se couber, usa essa testemunha.
Para pedido zero, verifica um ciclo para distinguir orçamento zero de
relógio esgotado. Se a projeção não couber, conserva o cálculo completo e
sua correção de borda. Nenhum ciclo/evento é omitido, e não se remove a
proteção contra overflow nem se muda o relógio.

[M] `test_event_budget.py` compara o caminho anterior, o novo e um oráculo
Python de inteiros arbitrários em **5.588 vetores**, incluindo fases,
limites de faixa, orçamento zero e UINT64_MAX. Todos passaram. O pequeno
benchmark do cálculo isolado mediu **0,090 s → 0,002 s** para 200 mil chamadas;
isso não mede a aceleração do sistema. As regressões reais de eventos e WFI
passaram em legado/racional (**191/191 e 168/167**). A composição otimizada
e a composição diagnóstica final passaram **590 verificações por modo** no
teste de recarga/firmware/encerramento.

Quatro medições intercaladas de IRQ100k, com diagnóstico desligado e o mesmo
Core, compararam duas DLLs cuja única entrada própria alterada foi
`arm_events.c`, com adição de `event_budget.h`. As medianas ao solicitar 3x
foram aproximadamente **1,254x antes e 1,271x depois**, com variação entre
rodadas maior que essa diferença. Não se conclui ganho sustentado do sistema
nem solução da regressão; nenhuma rodada atingiu 3x. Fontes exatas das duas
composições foram preservadas e conferidas por hash. Os relatórios são
`2026-12-20-event-budget.json`, `2026-12-20-budget-regression-*.json`,
`2026-12-20-budget-speed-*.json` e `2026-12-20-owned-budget-comparison.json`.

[C, M] O rastreio optativo `LASECSIMUL_LQEMU_TIMER_TRACE=1` registra até
48 disparos de SysTick a 168 MHz/1 ms. `LASECSIMUL_LQEMU_TIMER_TRACE_FROM_NS`
permite começar no trecho de WFI após os autotestes. O dispositivo registra
o prazo efetivo, o período fixo, a vinculação à fila e a amostra dos relógios
na dona. A fixture de placas passou a guardar também as janelas e os
intervalos brutos do pino SysTick. O diagnóstico não é habilitado por padrão.

[M] A causa da diferença de mediana foi demonstrada neste cenário:

- nos dois modos, o ptimer agenda intervalos de **999.999 ns**, decorrentes
  de seu período nativo fixo de 32 bits fracionários;
- o caminho anterior salta o deslocamento global (`bias`) durante WFI.
  Nos 48 pontos observados, esse deslocamento cresce de 90.863.077 para
  137.848.780 ns;
- no próprio, bias permanece zero e o tempo próprio avança por ciclos
  inteiros de **125.000/21 ps**. O despertar ocorre no primeiro desses
  ciclos que alcança o prazo; a ultrapassagem fica abaixo de um ciclo;
- os intervalos do pino no próprio foram **999.994, 999.995 ou 1.000.000 ns**.
  A mediana de 1.000.000 ns não significa que o ptimer passou a agendar
  outro período. Ela resulta da projeção da grade de ciclos preservada.

`analyze_owned_wfi.py` usa `Fraction`, sem chamar os helpers C, e confirmou
os **48 primeiros ciclos de retomada** e os **123 timestamps brutos de pino**
na mesma grade de fase durante os cinco fatores. A perturbação sintética
de um pino em 2 ns e a alteração de uma unidade de fase são detectadas.
O oráculo também verifica os prazos, o estado halted e a continuidade de
ciclos nos dois modos. Evidências em `2026-12-20-owned-steady-*.json` e
`2026-12-20-owned-wfi-phase-oracle.json`.

Essa prova localiza e explica a diferença no cenário medido. Não transforma
a comparação literal anterior em igualdade: seu `passed=false` permanece
histórico, e não se declara equivalência de todos os traces ou precisão
física de ciclos. A conservação de fase foi verificada no modelo atual de
um ciclo por instrução, incluindo WFI, não em todos os cenários de retomada.

O builder agora congela as fontes próprias e seu próprio script no diretório
da composição e recusa alterações desses arquivos durante a compilação.
As identidades continuam registradas nos relatórios. Produção não foi
promovida; capacidade em IRQ100k, tabela pública, lifecycle completo,
save/load, demais eventos, áudio/DMA e múltiplas placas continuam pendentes.
A auditoria de licenças não foi alterada por estas medidas e otimização.

### Continuação: admissão de request_exit e estacionamento explícito (20/12/2026)

[C] `exit_gate.c/.h` acrescenta uma barreira aos pedidos de saída do runner.
Uma palavra atômica reúne o fechamento permanente da admissão e a contagem
de chamadas admitidas. Cada pedido admitido protege a CPU e a flag do runner
até seu último acesso; pedidos posteriores ao fechamento não acessam esses
alvos. A dona fecha a admissão e só pode limpar os ponteiros emprestados
quando a contagem chega a zero. A aquisição no detach observa o término dos
produtores. O runner fechado precisa continuar vivo enquanto houver quem
possa referenciá-lo; não se reutiliza esse armazenamento para outra instância.

`lq_tcg_arm_runner_request_exit` passou a usar essa barreira. Os pedidos
próprios do módulo também passam pelo runner. No encerramento da fibra,
`lq_tcg_module_stop()` pode devolver pendente: nesse caso a fibra cede a vez
sem BQL, mantendo CPU, flag e vínculo SysTick vivos, e tenta novamente quando
o Core a retoma. Somente após a drenagem desvincula os eventos e conclui.
Isso protege esta família de pedidos, **não todos os cpu_exit/kicks nativos,
DMA, memória, callbacks ou a descarga do módulo**.

[M] `test_tcg_exit_gate.py` usa uma CPU real que executa duas instruções
Thumb. Uma thread estrangeira entra na solicitação e é mantida dentro dela
por uma interposição exclusiva do teste, antes do acesso nativo. A dona
confere recusa de detach antecipado, fechamento de novas admissões, retorno
do pedido já admitido, detach posterior, dez mil pedidos tardios rejeitados
e isolamento de outro runner. Passaram **10.030 verificações por relógio**,
legado e racional. Dois produtores deliberadamente incorretos — anunciar
drenagem antes do fim e aceitar pedido após fechar — falham nas verificações
correspondentes nos dois relógios. Os relatórios finais são
`2026-12-20-exit-gate-final-{normal,early-close,accept-closed}.json`.

[M] A prova no Core real encontrou uma falha adicional: o host de protocolo 2
iniciava shutdown após a primeira devolução da fibra, presumindo que ela já
estivesse estacionada para limpar I/O. A espera por request_exit pode devolver
a fibra antes desse ponto. Com o pedido mantido em andamento, o ensaio antigo
abortou na verificação nativa `lqemu_inproc_io_cleanup_done`, sem afrouxá-la.
O relatório `2026-12-20-exit-gate-held-life-1.json`, seu log e a composição
correspondente permanecem conservados; `2026-12-20-exit-gate-artifacts.json`
registra identidades e causa. A primeira invocação do componente também
conserva uma falha de nome de máquina inexistente, anterior à execução da CPU.

[C] A coordenação corrigida negocia **protocolo 3** pela nova entrada
`lqemu_stop_protocol_ex(3)` e consulta `lqemu_vcpu_quiescent()` antes de iniciar
shutdown/I/O. A espera respeita o mesmo prazo de stop e pode retornar pendente
para nova tentativa. O Core mantém o tratamento de protocolo 2 quando a DLL
não possui a entrada estendida. A nova DLL não anuncia a promessa de primeira
devolução já estacionada a um host antigo quando o runner próprio está ligado;
o recurso avançado deve usar o Core atualizado. A entrada da DLL é composta
da unidade original inteira vinculada ao inventário, com as novas exportações.
Essa unidade extra usa as mesmas opções de `system/main.c`, como no produtor
`mkdll.py` aceito; não se presume uma linha inexistente em compile_commands.

[M] Foram testadas duas DLLs separadas com o Core normal, sem a interposição
de SetEvent usada no teste controlado. A primeira tem o gate sem interpor
request_exit; a segunda é uma composição **exclusiva de teste** que mantém
um produtor admitido durante a primeira passagem de stop. Seu shim exige
devolução ao host, retomada na mesma dona, liberação do produtor e drenagem
antes do detach. O shim não integra a DLL normal. As composições e suas fontes
congeladas são identificadas por `exitGateProbe` e pelos comandos de ligação.

As duas campanhas, com runner desligado/ligado, passaram **590/590 e 590/591
verificações**, respectivamente: **32 threads principais juntadas, 32 fibras
finalizadas e sete pedidos deliberadamente mantidos/drenados**. Em cada uma
das 32 instâncias, o Core observou quiescência antes do shutdown. Os 64
autotestes do firmware continuaram exigidos em cada execução de guest.
Relatórios: `2026-12-20-exit-gate-protocol3-{native,held}-life-*.json`.

`QemuProcessManagerTest` ganhou uma DLL controlada de protocolo 3, separada
da de protocolo 2. Enquanto a dona não libera a quiescência, stop expira sem
iniciar I/O; após liberar, a nova tentativa completa e junta a thread nativa.
O mesmo teste com o Core anterior, fonte do commit `148063d0e`, passa pelas
verificações anteriores de despertar e falha precisamente no início precoce
de I/O. `test_inproc_quiescence.py` confere essa regressão e as duas campanhas
reais; evidência em `2026-12-20-exit-gate-core-quiescence.json`.

Regressões complementares passaram: run **105/105**, atomic **93/93**,
reset **313/313**, eventos **191/191** e WFI **168/167**, em legado/racional.
O teste de admissão de despertar do host, incluindo 30 mil callbacks tardios,
permanece aprovado. O Core atualizado com a DLL QEMU aceita anterior passou
também nos caminhos legado, limpeza negociada e pré-requisito de I/O ausente
(**26, 135 e 102 verificações**). Nenhum desses ensaios certifica uma fábrica
ou liberação completa de CPU; os objetos nativos continuam retidos.

O Core experimental `bc3c4c40…` foi ligado pelo alvo normal com diretório/nome
alternativos. Apenas `QemuProcessManager.obj` mudou contra os objetos da base
congelada. Seus símbolos referenciam SetEvent real e não o shim do teste.
As DLLs normais e de prova, os objetos e o relatório da falha anterior estão
vinculados por hashes em `2026-12-20-exit-gate-artifacts.json`. EXE/DLL/Core
de produção permanecem iguais. A tabela pública TCG, criação/destruição,
save/load, demais produtores e o aceite de desempenho/velocidades continuam
pendentes. Esta barreira não reduz as **247 pendências de licença**.

### 20/12/2026 — Livre e redução parcial do custo da IRQ

O seletor oferece **1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre**.
Livre configura `realTimeRate=0` e remove também o limite legado
`targetStepUs`, quando existente. A indicação de taxa medida continua
numérica: `0,00x` medido não significa Livre. Os testes do seletor, os 13
testes de ciclo de vida da extensão e a suíte do Scheduler passaram;
o teste de troca de taxa inclui também 5x e Livre. Commit `32fc0b5c6`.
O escopo transversal MCU/ESP32/FPGA/CLP e a preservação dos timestamps de
gráficos estão registrados no início deste documento. O aceite completo
desses motores e dos gráficos continua pendente.

No runner experimental, captura inicial e pré-disparo compartilham uma
aquisição de BQL; classificação da parada, captura final e pós-disparo
compartilham outra. O snapshot da publicação do relógio é reaproveitado
somente sem liberação de BQL e sem callbacks nativos entre as operações.
Após qualquer callback nativo, há nova captura. Não são retirados limites,
instruções, eventos ou validações do horizonte da fila. A amostragem inicial
preserva o contrato anterior de aceitar mudanças nativas de frequência
entre trechos e exige que a borda arredondada não anteceda a fila.

A primeira tentativa desse agrupamento recusou o boot durante uma mudança
de frequência: comparava fases de taxas diferentes antes da execução.
A observação recusada foi preservada em
`2026-12-20-irq-coherent-native-life-*.json/.log`. A versão corrigida passou
em **590/590 verificações** de ciclo de vida real, em **201/201** de eventos
legado/racional, e preservou **168/167** de WFI. Novos controles recusam
preparação falha, fase inválida e relógio anterior à fila sem executar guest.

Os testes de sinais passaram nos **seis modos**, em referência e candidato:
SysTick, UART, PWM e dead time mantêm as tolerâncias originais. O oráculo
de frações verificou 48 despertares e 141 timestamps de pinos do candidato,
incluindo Livre, na grade conservada `125000/21 ps`. Isso não certifica
todo o transporte de gráficos, FPGA/CLP ou equivalência de todos os eventos.
Relatórios: `2026-12-20-irq-final-steady-signals-{0,1,index,oracle}.json`.

**A regressão de IRQ a 100 kHz ainda não está corrigida integralmente.**
No comparativo final sem compilação concorrente, com duas medições de
quatro segundos por configuração em ordem alternada/invertida, as medianas
foram **1,19x** no runner anterior, **1,34x** no candidato e **1,56x** na
referência nativa. O ganho contra o anterior foi **12,65%**, mas o candidato
ainda ficou **14,15% abaixo da referência**. A variabilidade do hospedeiro
e o pequeno número de repetições impedem tratar esses valores como garantia.
`2026-12-20-irq-regression-status.json` conserva explicitamente
`passed=false` e `performanceRegressionResolved=false`; passar nos testes
funcionais não encerra a pendência de desempenho.

Instrumentação descartou entradas sem instruções e cálculo do orçamento
como causas dominantes. LTO ficou opcional no produtor experimental, sem
ganho sustentado demonstrado; não é ativado por padrão. Atalhos aritméticos
também foram experimentados e retirados da implementação final por não
eliminarem a diferença. As observações `irq-completion-*`, `irq-zero-*`,
`irq-budget-*`, `irq-lto-*`, `irq-quiet-*`, `irq-coherent-*`, `irq-final-*`
e `irq-clock-fast-*` permanecem como evidência das tentativas, não aceites.
O candidato retido é o de `2026-12-20-irq-coherent-rate-build.json`.
EXE/DLL/Core de produção e as 247 pendências de licença permanecem iguais.

### 20/12/2026 — finalização própria, espera atômica e investigação de 1,71x

O runner próprio agora encerra o par de execução em
`lq_tcg_module_process_data`: exige owner, ausência de BQL/execução ativa,
icount preciso sem replay e orçamento exatamente igual ao decrementador
restante. Todas as instruções já foram contabilizadas antes de capturar o
relógio e despachar eventos; não repete a atualização nativa dos relógios.
Retira a permissão restante e fecha o par uma única vez. O controle
`LASECSIMUL_LQEMU_RETAINED_FINISH=1` mantém a finalização anterior na mesma
DLL. O diagnóstico confere uma finalização para cada fatia, inclusive vazias.

`lq_tcg_clock_idle_next` encapsula a espera: captura o relógio uma vez,
escolhe o primeiro prazo Core/nativo e calcula uma vez o primeiro ciclo que
o alcança. Mantém limites de contador, bias, outros CPUs e contexto do
owner; não cobra instruções nem altera o orçamento. O chamador despacha
os eventos imediatamente sob a mesma BQL. O caminho anterior fica no
controle `LASECSIMUL_LQEMU_RETAINED_IDLE=1`.

O componente racional passou em **190 verificações**, preservando o oráculo
independente: **32 instruções, três ciclos de espera, 35 decorridos, sete
handlers e três timestamps MMIO**. Recusa bias divergente e excesso de
contador sem efeitos; atende um timer nativo vencido sem cobrar ciclos e
um futuro anterior ao Core no primeiro ciclo permitido. Duas tentativas de
teste presumiram incorretamente que `global+1 ns` sempre seria futuro da
CPU: nesse fixture, o último WFI já completou na CPU, mas ainda não foi
publicado no global. O cálculo correto retornou zero ciclos adicionais.
O teste corrigido coloca o prazo após a borda arredondada da CPU; as
observações falhas foram preservadas, sem alterar a implementação para
satisfazer aquela suposição.

A DLL normal `e072762f…`, em `2026-12-20-irq-idle-next-build.json`, passou
em **590/590** verificações de ciclo de vida real. Os sinais passaram nos
seis modos em referência, novo e controles anteriores. Os dois oráculos
`irq-idle-next-signals-{owned,retained}-oracle.json` confirmam os mesmos
48 despertares e a grade dos 152 timestamps de pinos de cada runner próprio.
O3/LTO ficou opcional no produtor experimental; seus testes funcionais
passaram, mas não houve eliminação sustentada da regressão e o padrão segue O2.

O novo comparador `benchmark_owned_irq.py` alterna três repetições de cada
caminho na mesma DLL. Confere identidade dos binários/fontes e que os
controles foram efetivamente usados. Na rodada O2, as medianas foram
**1,332x** no novo, **1,264x** nos controles anteriores e **1,588x** no nativo.
O gate continua **falso**. As amostras de PC do diagnóstico separado
`--pc-sample` ajudam a localizar custo, mas não são usadas como aceite de taxa.

**Pedido do usuário: investigar a amostra de 1,71x, não descartá-la.**
`irq-idle-next-throughput-0-owned.json` mediu **1,714x** com os mesmos hashes,
opções e firmware das amostras de **1,328x/1,332x**. Os blocos de cerca de um
segundo foram **1,730/1,757/1,764/1,606x**: o ganho foi sustentado.
As proporções de instruções, fatias, eventos nativos e espera por SysTick
concordam dentro de 0,1%; o resultado IRQ `[V]` mediano é 167830 em todos.
A rápida executou mais trabalho no tempo real disponível, com a mesma
relação temporal virtual. Não foi encontrada opção diferente nessa execução.

O observador externo opcional do benchmark lê contadores da thread dona
existente, sem alterar Core/DLL. Registrou tempo de CPU, uso por processador,
page faults e indicadores de energia/estacionamento do Windows. Na mesma
DLL, uma nova execução sustentou blocos de **1,75x**, enquanto outras ficaram
perto de 1,3x **no mesmo endereço de carga**. Portanto, a diferença inicial
de endereço (`…BFFD0000` contra `…C01A0000`) não explica sozinha a variação.

O Windows estava no plano **Equilibrado**, com 28/32 processadores lógicos
marcados para estacionamento; a carga sem afinidade concentrou-se nos quatro
primeiros. Em testes alternados de seis segundos, mantendo a DLL original:

| Afinidade da thread do Core filho | Rodada 1 | Rodada 2, com PDH |
|---|---|---|
| livre para o Windows | 1,150–1,182x | 1,208–1,298x |
| processador lógico 2 | 1,316–1,336x | não ensaiado |
| processador lógico 19 | 1,474–1,482x | 1,474–1,485x |
| processador lógico 4 | não ensaiado | 1,535–1,541x |

A primeira rodada reproduziu **26,77%** de ganho apenas pela alocação da
thread. A afinidade foi restaurada em todos os testes; o plano de energia
não foi modificado. Os indicadores PDH são dados reportados pelo Windows,
não prova isolada de frequência física ou de qual CPU executou uma thread
sem afinidade. `QueryThreadCycleTime` não é convertido para GHz.

**Conclusão delimitada:** há capacidade real acima das medições lentas e
um efeito grande do hospedeiro foi reproduzido. A causa exata da execução
original de 1,714x não está provada: ela não registrava alocação, frequência
e contadores do host. Não se atribui retrospectivamente aquela execução a
um núcleo específico. O analisador `analyze_irq_outlier.py` confere hashes,
fontes congeladas e dados; a evidência está em `irq-171-analysis.json` e
nos índices `irq-171-{observe,affinity,frequency}-index.json`.

**Próxima hipótese de código, ainda não implementada/aceita:** o TIM real
é `hw/timer/stm32_timer.c`. Limpar SR passa por `settle/arm`, rearma o
QEMUTimer, e o wrapper de `icount_start_warp_timer` pede saída se a CPU está
executando. Os contadores mostram cerca de duas fatias por IRQ. Investigar
limitar a permissão restante no último acesso MMIO da TB, em vez de retornar
ao laço completo. Não basta suprimir a saída: um novo timer pode anteceder
o orçamento preparado. Uma eventual redução deve excluir a permissão
retraída dos ciclos decorridos e dos timestamps MMIO, preservar pedidos de
stop/exit e cobrir atomics, mudanças de taxa e eventos nativos/Core.

Esses resultados não encerram a regressão, a tabela pública TCG, o ciclo de
vida completo, os demais motores ou o aceite integral de Livre/3x. As 247
pendências de licença e os binários de produção permanecem iguais.

### 20/12/2026 — prazo limitado no rearme e remoção do segundo kick

A investigação acima produziu uma correção experimental, ainda opt-in. Limitar
o orçamento em `icount_start_warp_timer` isoladamente não resolveu: em nove
execuções na CPU lógica 4, as medianas foram 1,412x próprio, 1,775x nativo e
1,453x com rearme anterior (`irq-rebudget-pinned-index.json`). O trace de PC
mostrou a mesma saída depois da escrita em TIM2->SR, mesmo restando orçamento.

Havia um segundo pedido de saída: `timerlist_rearm` chama `timerlist_notify`,
cujo `qemu_timer_notify_cb` chama `qemu_cpu_kick(current_cpu)`. Agora o código
próprio consome o rearme somente da fila virtual principal, na thread dona,
durante MMIO preciso e fora do despacho de callbacks, depois de aplicar o
novo limite. Outros contextos mantêm o caminho anterior. Pedidos de saída já
pendentes permanecem preservados. Não há supressão global de notificações.

O orçamento só diminui. A permissão retirada fica separada dos ciclos
decorridos e dos timestamps MMIO; nunca representa tempo executado. Para
prazo futuro usa-se o primeiro ciclo que o alcança; prazo vencido permite
zero instruções adicionais. `LASECSIMUL_LQEMU_RETAINED_REARM_EXIT=1` conserva
o controle anterior na mesma DLL.

`irq-owner-rearm-pinned-index.json` registra nove execuções intercaladas,
três por caminho, mesma DLL/Core/firmware, thread dona fixada na CPU lógica 4
com afinidade restaurada. Medianas:

| caminho | velocidade medida |
|---|---:|
| próprio com prazo limitado e notificação consumida | 1,7593x |
| nativo | 1,7244x |
| próprio com rearme anterior | 1,4321x |

Ganho de **22,84%** sobre o rearme anterior; próprio/nativo **1,0202**.
O gate de regressão de IRQ100k passou nesta campanha. Isso substitui o
resultado negativo para esta revisão experimental, sem apagar as campanhas
anteriores nem provar a causa histórica exata da amostra original de 1,714x.

Validação adicional em `irq-owner-rearm-validation.json`:

- ciclo de vida real pelo Core, caminhos nativo/próprio, aprovado;
- componentes prepared, host-io, accounting, run, atomic e reset aprovados;
- retração mantém os 28 timestamps MMIO e detecta o controle negativo que
  cobra permissão não executada (`irq-rebudget-*-retract*.json`);
- firmware `timer_rearm.c`: 64 prazos TIM2 durante CPU ocupada, oito períodos
  e oito fases; deltas DWT exatamente iguais em próprio/controle/nativo;
- sinais nas velocidades 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre aprovados;
- oráculo racional de WFI aprovado, 48 despertares, fase e pins verificados,
  incluindo os dois controles negativos de fase/tempo.

Dois erros de premissa dos testes ficaram preservados: ARR=0 bloqueia o
timer neste modelo e expirou o timeout nos três caminhos; os outros 56
casos iniciais coincidiram. A rodada final usa períodos ativos. A primeira
captura de sinais configurou a variável errada de início de trace e incluiu
startup ativo; o oráculo de WFI a rejeitou. A captura separada `steady-signals`
usa `LASECSIMUL_LQEMU_TIMER_TRACE_FROM_NS=700000000` e passou sem relaxar o
oráculo. Os relatórios originais permanecem intactos.

**Limites:** nenhuma promoção para produção; o runner continua opt-in.
Ainda falta repetir o teste específico com produtor de saída retido nesta
revisão e concluir o escopo das etapas originais, inclusive ciclo de vida
completo, API pública, demais produtores e motores. A exigência global de
velocidade continua incluindo FPGA, CLP, gráficos e timestamps virtuais.
As 247 pendências da auditoria não são contagem de bibliotecas restantes.

### 20/12/2026 — parada retida revalidada e bootstrap ARM sem a placa antiga

**Revalidação do rearme:** a composição `irq-owner-rearm-gate-build.json`
contém as mesmas entradas próprias da DLL normal, acrescidas somente do
probe de produtor retido. `irq-owner-rearm-held-life-campaign.json` passou
com a opção desligada/ligada. No caminho próprio, sete instâncias produziram
a sequência `pending/resumed/drained`, sempre na mesma thread dona. Assim,
o Core cedeu a fibra para concluir o pedido admitido antes de desligar I/O.
`irq-owner-rearm-held-validation.json` reúne essa evidência com desempenho,
MMIO e sinais. A pendência específica de repetir esse teste foi atendida;
liberação integral do grafo da CPU permanece separada.

**Construção própria inicial:** `arm_core.c/.h` substitui a necessidade de
instanciar a máquina STM32 para obter uma CPU. Cria um objeto contêiner com
ARMv7M, raiz privada de 32 bits e clock próprio. Aceita o perfil interno
Cortex-M4F, Hz, número de IRQs e bits de prioridade. Confere configuração
antes de realizar; exige bootstrap TCG/icount preciso, BQL e nenhuma CPU
anterior. Esse é um componente para o backend futuro, não o backend público.

A relação de referências QOM é explícita: pai e chamador têm referências
distintas. O caminho canônico do clock é atualizado depois de anexar o
contêiner ao pai. Descarte só é permitido para objeto novo sem mapeamentos
nem tentativa de realização; grafo realizado ou parcialmente falho fica
retido. Não se esconde ausência de rollback atrás de um destroy que vaze.

O teste registra uma máquina própria mínima, mapeia flash/RAM/MMIO e
executa instruções Thumb reais: cálculo 41+1, escrita MMIO 42, leitura 99,
WFI, IRQ0, retorno da exceção e reset de energia sem apagar a RAM. Os
timestamps incluem os meios nanossegundos do clock de 16 MHz, projetados
para ns. Não carrega periféricos nem código de inicialização do STM32 antigo.

`arm-core-bootstrap-final-normal.json` passou com **77 verificações por
relógio**, legado e racional. Os controles `final-wrong-model` e
`final-double-clock` rejeitam respectivamente CPU Cortex-M3 e clock duas
vezes mais lento na verificação apropriada. O driver vincula inventário
aceito, fontes nativas CPU/ARMv7M/main, fontes próprias, objetos e link map;
o main nativo fica ausente do link. A base aceita permanece intacta.

Os quatro relatórios iniciais reprovados foram conservados: referência QOM
emprestada tratada como própria; suposição de que toda fatia executaria;
índice MMIO contado a partir de um; e retorno booleano de IRQ comparado com
zero. São correções de ownership e de premissas do teste, sem relaxar os
15 ciclos/instruções de convidado e quatro acessos MMIO finais.

**Ainda incompleto:** ARMv7M/NVIC/SysTick e infraestrutura de CPU continuam
nativos; não há exclusão de licença adicional nesta entrega. A construção
é de bootstrap único, não create/destroy em runtime. Falta aposentadoria
completa com rollback, adaptação à tabela pública, descritor ligando CPU,
memória e periféricos e aceite no Core. Nenhuma etapa integral foi marcada
como concluída por este teste isolado.

### 20/12/2026 — desligamento dos produtores do núcleo construído

`lq_tcg_arm_core_quiesce_devices` implementa a primeira fase do encerramento
do núcleo próprio. A realização nativa ARMv7M não fornece um teardown
recursivo completo: desfazer o pai não cancela o ptimer do SysTick nem os
callbacks dos clocks. Além disso, `qdev_unrealize` sozinho mantém os filhos
no barramento de sistema e, portanto, na árvore de reset.

A nova operação exige a thread dona, BQL, nenhuma execução/MMIO ativa,
trabalho nativo já atendido e o gate de saída fechado/drenado. Confere todos
os dispositivos e os seis mapeamentos suportados antes da primeira alteração.
Então desliga três callbacks de clock, libera o timer do SysTick, desconecta
duas saídas IRQ, remove os seis overlays e quatro registros VMState.
Os quatro dispositivos são retirados dos pais QOM/barramento/reset, mantendo
referências explícitas para não finalizar memória ainda observável por RCU.
Atende os commits de mapeamento na dona antes de invalidar a ligação CPU do
runner. A repetição com o mesmo runner é idempotente; outro runner é recusado.

`arm-core-retire-final-normal.json` passou nos relógios legado e racional:
15 instruções de convidado e quatro acessos MMIO com os mesmos timestamps;
**127 verificações mais dez mil rejeições tardias** por relógio. O teste arma
um SysTick futuro, exige seu desaparecimento da fila, confere que sete
endereços anteriores deixam de ser acessíveis, altera o clock e executa reset
nativo após retirar os dispositivos. Os registros de CPU e seu espaço de
endereços continuam vivos, conforme o contrato desta fase.

Os controles `final-keep-timer`, `final-keep-clock`, `final-open-gate` e
`final-keep-bus` foram detectados na verificação específica em ambos os
relógios. Recusas sem BQL, de outra thread, durante MMIO e com trabalho
nativo pendente também são exercitadas. O teste atende o trabalho e repete
a operação sem descartar a CPU prematuramente.

**Próxima fase ainda necessária:** retirar os listeners/espaços de endereço,
concluir callbacks RCU, aposentar TCG/CPU e liberar as referências retidas,
incluindo rollback de realização parcial. Essa entrega não é destroy completo,
não muda a tabela pública nem remove entradas da auditoria de licenças.

### 20/12/2026 — espaços privados retirados com confirmação após RCU

A fase seguinte do núcleo construído é
`lq_tcg_arm_core_retire_address_spaces`. Exige os dispositivos já desligados,
thread dona/BQL e nenhum trabalho pendente. A composição
`arm_address_space.inc` usa a definição privada original de CPUAddressSpace
no fim da unidade physmem completa, conferida contra o inventário aceito.
Não copia o layout. Restringe-se a uma CPU e um espaço privado com a raiz
esperada; configurações incompletas ou diferentes são recusadas.

Desligar o listener enfileira um último commit que ainda usa o slot da CPU.
A nova operação atende esse trabalho antes de destruir o array. O espaço
de endereço e seu armazenamento são aposentados pelos callbacks nativos;
uma confirmação própria fica atrás deles na fila RCU. O chamador conserva
o contêiner e pode consultar a confirmação sem bloquear sob BQL. Repetir a
operação na dona não repete a destruição.

`arm-core-as-first.json` passou em legado e racional, com **149 verificações
mais dez mil rejeições tardias** em cada modo. Um leitor estrangeiro real
mantém uma época RCU aberta antes da retirada. O teste observa as chamadas
efetivas de `g_free`: o array de slots é liberado depois do commit da dona,
enquanto o armazenamento do espaço permanece vivo. O leitor ainda consulta
o nome do espaço retirado. A confirmação só aparece após soltar o leitor,
executar os callbacks e observar a liberação do espaço. CPU, seus registros
de VMState e o cache TCG continuam vivos nesse momento.

Os controles `as-keep-listener`, `as-skip-commit` e `as-early-completion`
foram detectados em ambos os relógios, antes de usar memória inválida. As
regressões `as-disabled` e `as-devices-only` mantiveram respectivamente as
77 e 10.127 verificações anteriores. As 15 instruções de convidado e os
quatro acessos MMIO continuam com **250, 312, 812 e 875 ns**, conferidos
também por oráculo de frações. Recusas sem BQL, de outra thread, antes da
quiescência dos dispositivos e com trabalho pendente preservam os recursos.

`arm-core-as-campaign.json` vincula os seis relatórios, fontes congeladas,
identidade da base e os includes nativos responsáveis pela liberação adiada.
O driver prova pelo link map que o objeto physmem original foi substituído
pela composição e que o main nativo está ausente. A base aceita não mudou.

**Limite da confirmação:** os callbacks do espaço e do seu armazenamento
terminaram. Isso não afirma que todos os callbacks aninhados de FlatView,
ou todo o runtime, foram drenados. Ainda faltam estacionar/retirar a dona,
liberar CPU/TCG/backing e referências dos dispositivos/contêiner, tratar
rollback de realização parcial e conectar o backend público. O teste atual
mantém a CPU no loop nativo; a liberação final precisa provar que esse loop
não voltará a usá-la. Sem promoção, fechamento de etapa integral ou mudança
na contagem da auditoria de licenças nesta entrega.

### 20/12/2026 — retorno da fibra dona provado no núcleo sem placa antiga

O probe do núcleo agora aceita `--owner-fiber`. A máquina é inicializada
numa thread de I/O; a CPU executa numa fibra real de outra thread. Usa as
entradas nativas de preparação de parada e de retorno da dona. Depois de
executar as mesmas 15 instruções, retirar dispositivos e aposentar o espaço,
o host pede parada, retoma a fibra até ela retornar, verifica a saída da
dona, elimina a fibra e só então permite encerrar I/O e juntar a thread.

O teste intercepta a chamada real de `rcu_unregister_thread` e exige uma
saída na thread física dona. Não infere o desprendimento somente de uma
mensagem de log. `arm-core-fiber-observed-normal.json` passou nos dois
relógios, com **159 verificações mais dez mil rejeições tardias** por modo.
O controle `observed-fiber-skip-stop` omite o pedido cooperativo e é
detectado ao exigir o retorno da fibra. Os timestamps MMIO continuam iguais.

A primeira versão do contador de desprendimento foi armada na thread de
I/O, depois da limpeza, e falhou nos dois relógios. O relatório
`fiber-final-normal.json` foi preservado; a revisão aceita arma o observador
na thread dona antes da entrada na fibra. A saída nativa já ocorria; o
erro estava no ponto de ativação do observador, sem relaxamento da guarda.

**Escopo:** máquina mínima sem produtores externos de I/O. A thread de I/O
aguarda o retorno da dona antes de limpar; isso não substitui o aceite do
protocolo Core/I/O com periféricos e produtores concorrentes. CPU/TCG,
backing e contêiner ainda são retidos. Essa prova habilita a implementação
seguinte de retirada dos registros e liberação da CPU após a dona sair.

### 20/12/2026 — retirada dos registros e liberação efetiva da CPU

A rota experimental agora libera o objeto CPU, em vez de apenas retê-lo
depois da parada. `lq_tcg_arm_core_retire_cpu` só aceita a dona definitivamente
encerrada, espaços de endereço já reclamados, BQL e ausência de execução ou
trabalho pendente. Exige a CPU privada única e o conjunto conhecido de
registros; a fase anterior elimina breakpoints/watchpoints/hit e aliases
de hardware enquanto a dona e o TLB ainda estão disponíveis.

`arm_retire_tcg.inc` é composto na unidade tb-maint completa vinculada ao
inventário. Limpa TBs, ligações de páginas e estado de regiões de código sem
pedir trabalho à dona que já saiu. Em seguida, a operação desfaz a realização
da CPU, retirando sua lista/VMState e aposentando TLB/cache; limpa GDB e os
ponteiros nativos cujo armazenamento foi liberado. Uma confirmação RCU
própria fica depois dos callbacks de retirada. O recibo possui `rcu_head` no
início, como exige o RCU nativo, sem alterar o primeiro campo Object do QOM.

Depois da confirmação, `lq_tcg_arm_core_release_cpu` recusa referências
externas restantes, libera os 96 bytes de MPU privado, desfaz os vínculos do
grafo à CPU e libera o objeto. Repetir as operações no contêiner vivo é seguro.
Isso ainda não libera os dispositivos/contêiner, backing ou contextos/JIT
globais do tradutor.

`arm-core-cpu-after-free-seeded.json` passou nos relógios legado/racional,
com **195 verificações e dez mil rejeições tardias por modo**. O teste semeia
três breakpoints e três watchpoints, incluindo flags de GDB, CPU e zero,
aliases de hardware e um hit. Confere limpeza, ausência de registros GDB e
VMState, liberação real do cache e do objeto CPU por `g_free`/`qemu_vfree`.
Um leitor RCU real segura CPU/cache durante a retirada; a confirmação e a
liberação não podem antecipá-lo. Uma referência externa adicional também
bloqueia a liberação até ser devolvida. Depois da liberação efetiva, pedidos
de exit são recusados e run retorna erro preservando sua saída.

A limpeza dos pontos de depuração já esvaziava a tabela de TBs nesse caso.
Para não confundir contador de flush com remoção real de código, o cenário
`after-free-translated`, com `--no-debug-seed`, manteve **nove TBs antes e zero
depois**, em ambos os relógios. Passou com 188 verificações mais dez mil
rejeições por modo. Os dois cenários preservam as 15 instruções de convidado
e os quatro acessos MMIO em **250, 312, 812 e 875 ns**.

Os quatro controles `final-cpu-skip-flush`, `final-cpu-keep-registration`,
`final-cpu-early-completion` e `final-cpu-skip-mpu` foram detectados nas
guardas correspondentes nos dois relógios. Os caminhos anteriores
`final-owner-retained` e `final-disabled` mantiveram respectivamente 10.159
e 77 verificações. `arm-core-cpu-campaign.json` vincula esses oito casos,
fontes exatas, identidade da base e oráculo de timestamps; os relatórios
de desenvolvimento anteriores também foram preservados no arquivo de fontes.
O link map exclui os objetos originais physmem/tb-maint substituídos pelas
composições e o main nativo. Nenhum binário da base aceita foi alterado.

**Recriação ainda pendente:** remover a última CPU não zera as referências
estáticas do RR nativo à thread/condição antigas. O bootstrap agora registra
que o runtime já foi usado, inclusive numa tentativa de realização, e recusa
outra CPU mesmo quando `first_cpu` está vazio. O teste confirma essa recusa
sem criar um objeto CPU novo; o descarte do contêiner novo não realizado
continua válido. Isso impede reutilização de armazenamento liberado, mas
não implementa create/destroy repetido no mesmo runtime.

**Continuidade do escopo:** ainda faltam liberar os dispositivos/contêiner e
backing, tratar as referências restantes/FlatViews e a realização parcial,
concluir contextos/JIT globais, reinício e backend público e integrar o MCU
por descritor no Core. A retirada desta CPU não conclui a etapa 4, não promove
binários e não reduz a contagem de pendências da auditoria de licenças.

### 20/12/2026 — liberação do grafo realizado e memória do chamador

`lq_tcg_arm_core_dispose(&core)` completa o descarte do contêiner que foi
realizado com sucesso, depois das confirmações de espaços de endereço/CPU e
da liberação da CPU. Exige BQL, dona encerrada, nenhum mapeamento do chamador
restante e os dispositivos já desligados. Verifica as referências retidas
dos quatro dispositivos e de seus filhos QOM: regiões, clocks de entrada e
IRQs. Recusa owners ainda retidos por visões antigas de memória ou clientes.

O vínculo interno ARMv7M->memory pode possuir uma referência da região;
é removido/restaurado durante a verificação para distinguir essa referência
de um pin externo, preservando o vínculo numa recusa. Só depois da validação
completa libera os quatro dispositivos, exige suas contagens em zero, retira
o contêiner do pai e devolve a referência do chamador. O ponteiro externo é
zerado antes de retornar; uma chamada com ponteiro já NULL é idempotente.
Ponteiros emprestados do grafo deixam de ser utilizáveis após sucesso.

`arm-core-graph-final-normal.json` passou em legado e racional com **229
verificações mais dez mil rejeições tardias por modo**. O teste mantém uma
FlatView real de antes da quiescência: ela conservava, entre outras, cinco
referências ao DWT, diante da referência própria esperada de um. O descarte
é recusado; depois de devolver a visão e concluir seu callback RCU, pode
prosseguir. Também testa pins adicionais de contêiner, dispositivo, clock
raiz, clock de entrada, região interna, região raiz, IRQ e owner de MMIO.
As recusas não apagam o vínculo de memória nem liberam o contêiner.

As chamadas efetivas de `g_free`/`qemu_vfree` confirmam a liberação do contêiner,
de três clocks e de uma IRQ monitorados. O vínculo QOM do contêiner no pai
desaparece. Run é recusado preservando a saída e exit continua recusado após
a liberação do grafo. O cenário `final-translated` passou com 222 verificações
mais dez mil rejeições, conservando **nove TBs antes e zero depois** da retirada.
Ambos preservam as 15 instruções e os timestamps MMIO **250/312/812/875 ns**.

**Memória pertencente ao chamador:** o probe destaca os mapeamentos e, depois
de liberar o grafo, retira seus três wrappers de região. Um leitor RCU real
impede a liberação antecipada dos dois RAMBlocks. Ao concluir essa fase,
os dois buffers pré-alocados continuam vivos, conforme seu contrato de posse;
o chamador então os libera explicitamente. O teste observa os dois frees
de RAMBlock e os dois frees de buffer, evitando confundir retirar mapeamento
com liberar armazenamento. A API do contêiner não assume a posse desses buffers.

Os controles `final-graph-ignore-core-pin`, `final-graph-ignore-clock-pin`,
`final-graph-keep-devices` e `final-graph-keep-container` são detectados nos
dois relógios. As regressões `final-cpu-only` e `final-disabled` mantêm os
fluxos anteriores. `arm-core-graph-campaign.json` reúne os oito casos,
oráculo de timestamps, identidades da base e fontes exatas congeladas.
As observações iniciais sem o cleanup dos buffers também são preservadas,
sem equivalerem ao aceite final da sequência completa do chamador.

**Escopo ainda aberto:** esse descarte vale para o grafo de bootstrap privado
realizado com sucesso. Ainda faltam rollback de realização parcial, encerramento
global do runtime/contextos/JIT, recriação, backend público e integração do
MCU por descritor no Core. Não é aceite de unload arbitrário nem de leitores
que continuam acessando MMIO durante o encerramento; produtores e usuários
devem ser interrompidos antes da quiescência. As demais etapas originais,
velocidades/motores e pendências da auditoria continuam preservadas.

### 20/12/2026 — encerramento terminal de RCU e armazenamento TCG do bootstrap

`runtime_shutdown.c/.h` acrescenta `lq_tcg_runtime_shutdown()`: operação
interna, com BQL, depois de retirar produtores, CPU, grafo e backing do
chamador. Exige retorno da dona, nenhuma CPU registrada, barreira de I/O
concluída e opt-ins RCU/código/contextos. Recusas anteriores ao início não
alteram a saída. Depois do join, falhas de liberação retornam `-EIO` com
progresso parcial e permitem repetir as fases restantes. O sucesso repetido
conserva o recibo sem repetir frees. A recuperação de falha parcial ainda
não recebeu injeção de falha de allocator nesta campanha.

`test_tcg_arm_core.py --release-runtime` implica o descarte do grafo. Negocia
o protocolo nativo 2 em duas threads físicas: estaciona a dona sem executar
guest, realiza `qemu_cleanup` na thread de I/O e conclui a barreira de detach.
Após o retorno real da fibra, retira CPU/grafo/backing e só então autoriza
RCU/TCG. Usa as funções nativas existentes para preparar TBs, drenar/join RCU,
retirar JIT e liberar código/contextos. Os caminhos opcionais alternativos de
retirada nativa de CPU/MPU/AS são desativados: o componente próprio já os retirou.

`arm-core-runtime-campaign.json` passou nos relógios legado e racional, com
e sem pontos de depuração semeados: **10.250/10.243 verificações por modo**.
O observador confirma o join real da thread `call_rcu`, além dos 128 callbacks
recursivos do selftest e zero pendências. Um leitor externo registrado mas
fora de seção de leitura causa recusa antes do join. Também há recusas sem
BQL, antes do retorno da dona e com o opt-in RCU desligado.

`VirtualQuery` confirma `MEM_COMMIT` antes e `MEM_FREE` depois no endereço do
prólogo. A reserva executável liberada mede **1.073.741.824 bytes**; esse número
não representa RAM física recuperada. Os contextos reportam **70.236 bytes
conhecidos**, e wrappers de allocator observam frees reais de contexto, pool
e restrições. Os ponteiros de execução/contexto são limpos. A repetição e os
selftests de armazenamento compartilhado passam.

Os três controles negativos omitem join, código ou contextos e são detectados
nos dois relógios. `graph-only` mantém 10.229 verificações e `disabled`, 77.
O cenário sem depuração conserva nove TBs até a retirada e termina com zero;
as 15 instruções e os timestamps MMIO **250/312/812/875 ns** são preservados.
O primeiro relatório do controle de contextos esperava uma falha posterior,
mas o contexto ainda vivo já causava aborto antes. A observação permanece;
`runtime-skip-contexts-v2` corrige apenas a identificação dessa falha. Fontes
exatas de todas as observações estão congeladas no arquivo da campanha.

**Escopo aberto:** outras raízes globais de QEMU/GLib, recriação, unload
arbitrário, rollback parcial, backend público e integração do MCU por descritor
no Core. O protocolo nativo 2 não substitui o aceite do protocolo 3 no Core.
As demais etapas originais, 247 pendências da auditoria e velocidades globais
1,00x a 3,00x/Livre para MCU, FPGA, CLP e demais motores continuam abertas.
Os binários experimentais não foram promovidos para produção.

### 20/12/2026 — mapeamento próprio ligado ao bootstrap e recibo de retirada

O probe `--owned-mappings` conecta `arm_map.c` à CPU privada: flash, RAM e
MMIO deixam de ser instalados manualmente pela fixture. A CPU é realizada
sem esses mapas; a dona instala as três regiões e executa reset para ler os
vetores. O guest Thumb, IRQ, WFI e segundo reset usam esse caminho. A unidade
TLB aceita é composta com a ponte de fault já existente, preservando MPU e
política de permissões. O linkmap comprova a retirada da unidade TLB original.
Sobreposição de RAM/flash e tentativa de mapear o NVIC são recusadas.

A integração expôs uma pendência de ciclo de vida: o registro TLS de um mapa
vazio ainda conserva seu contexto IO/CPU. `lq_tcg_arm_map_bound()` consulta esse
registro na dona; `quiesce_devices()` retorna `-EBUSY` até ele ser destruído.
Não é suficiente contar sub-regiões. A consulta não muda o layout do contexto
IO nem transfere a posse de seus buffers.

Também ficou explícita uma diferença entre destacar e liberar: destruir uma
FlatView pode finalizar os wrappers de região e só então agendar a retirada
dos RAMBlocks. `drain_call_rcu()` garante os callbacks anteriores à barreira;
não garante os que esses callbacks ainda vão gerar. A primeira observação
preservada falhou ao exigir o free dos RAMBlocks depois de uma só barreira.

`lq_tcg_arm_map_destroy_tracked()` acrescenta um recibo separado, inicialmente
zerado. Retira regiões e registro, mas só confirma a liberação depois da
finalização efetiva de todas as regiões que estavam presentes e dos callbacks
RAMBlock correspondentes. Não cobre regiões removidas antes dessa chamada.
O hook de armazenamento conserva o allocator nativo, libera os metadados e
só depois a última região agenda o recibo, atrás dos RAMBlocks. O chamador
mantém IO, recibo e buffers vivos, encerra produtores e consulta a conclusão
sem bloquear sob BQL. Reusar um recibo já iniciado é recusado.

O teste mantém uma FlatView real e uma referência QOM adicional à região de
RAM. Mesmo depois de devolver a visão, esse pin conserva metadados/RAMBlock
e impede o recibo. Ao devolver o pin sob BQL, a liberação termina; wrappers
observam três frees de metadados e dois de RAMBlock. Os buffers pré-alocados
continuam vivos e só então são liberados pelo chamador. A observação inicial
que devolvia esse pin fora do BQL também permanece registrada; o teste final
respeita o contrato de finalização dos MemoryRegions.

Os cenários normal e sem depuração preservam 15 instruções e MMIO em
**250/312/812/875 ns**, com **10.279/10.272 verificações por relógio**. O fluxo
sem liberação global mantém 10.258 verificações. Os controles ignoram o mapa
vazio, antecipam o recibo ou deixam de publicá-lo. A campanha mantém também
as regressões do encerramento global anterior e do caminho desativado, nos
relógios legado e racional, com fontes exatas congeladas.

**Objetivo preservado:** isto liga componentes que a tabela pública precisará
usar; não registra `tcg-arm` como backend completo. Ainda faltam aplicação
atômica de estado, criação/destruição públicas, rollback, recriação e integração
do MCU por descritor no Core, além das outras etapas originais. As 247
pendências da auditoria e os aceites globais de 1,00x a 3,00x/Livre para MCU,
FPGA, CLP e demais motores continuam abertos. Não há promoção dos binários.

### 20/12/2026 — primeira aplicação própria do estado CPU/common/ARM

`engine/cpu/tcg/arm_restore_cpu.c/.h` acrescenta a parte de CPU necessária a
uma futura operação agregada de load. A função valida contexto de dona/BQL,
icount preciso e ausência de trabalho nativo pendente. O decoder existente
produz uma cópia limitada dos dados; exceções reservadas no IPSR também são
recusadas. Só depois começa a aplicação, sem parsing adicional ou chamada
que retorne falha depois de modificar os campos. Não há carregamento nativo
de VMState a partir do arquivo recebido.

A aplicação restaura registradores, flags/xPSR, FPU/FPSCR e seus parâmetros,
MPU, stack banks, monitores exclusivos, estado de exceção/falha/energia,
interrupções e ciclos da API. Usa os tipos e setters nativos; não copia o
layout privado de um loader. Campos não usados pelo M4 nos arquivos de
registradores A/R/A64 são zerados conforme a gramática validada. Recalcula
hflags e invalida TLB/TBs. Preserva os pontos de depuração configurados,
remove hits transitórios e descarta a permissão preparada sem executar ou
cobrar instruções. O contador bruto e todos os relógios permanecem iguais.

**Fronteira intencional:** isto ainda não é o `load()` público. Não aplica
NVIC/SysTick/DWT, não traduz uma época passada, nem autoriza executar serviços
ou reamostrar as linhas externas da placa. O chamador deve excluir produtores,
coordenar esses estados e fazer process/prepare antes de retomar. A restauração
agregada terá de concluir essas fases sem executar guest entre elas. Não se
publicou uma tabela `tcg-arm` parcialmente funcional.

`test_tcg_arm_core.py --restore-cpu --release-runtime` usa a CPU privada com
flash/RAM/MMIO próprios e passa por cinco fronteiras reais: PC **268** em WFI,
PC **514** dentro da IRQ externa 0 com IPSR **16**, PC **268** após exception
return, PC **270** após continuar e PC **268** em WFI depois do reset de energia.
Os ciclos locais salvos são **6/7/8/9/6**. Em cada ponto, a fixture corrompe
deliberadamente registradores, flags, FPU, MPU e campos de CPU, aplica a cópia
e compara o arquivo nativo inteiro byte a byte. Isso também confere que
controladores e relógios não foram alterados. A repetição é idempotente;
os pontos GDB ficam configurados, mas seu hit transitório é limpo.

Nos dois relógios, a execução prossegue com a IRQ real e termina nas mesmas
**15 instruções**, quatro MMIO e timestamps **250/312/812/875 ns**. O fluxo de
descarte de mapas, CPU, grafo, backing, RCU e contextos continua funcionando.
São **10.602 verificações por modo** no cenário normal e **10.595** sem a
semeadura final de pontos de depuração. O observador registra **zero chamadas
de load nativo**.

Há **45 recusas preservando o estado por relógio**: arquivo malformado ou
truncado, modelo/clock incompatível, PC inválido, IPSR reservado, falta de BQL,
outra thread e trabalho nativo pendente. Uma chamada durante MMIO ativo também
é recusada. Os quatro controles omitem GPRs, FPSCR ou bases MPU, ou escrevem
antes da validação. As regressões de mapas sem restore e do caminho desativado
permanecem na campanha `arm-core-restore-campaign.json`, com fontes congeladas.

O aceite continua restrito a esta parte de CPU no perfil Cortex-M4F. Aplicação
agregada de controladores/relógios, origem fracionária, política de serviços e
linhas da placa, rollback/recriação, backend público e integração por descritor
no Core continuam abertos. Não há redução das 247 pendências da auditoria,
promoção de binários ou aceite global de 1,00x a 3,00x/Livre para MCU/FPGA/CLP.

### 20/12/2026 — restauração agregada nativa e saída após IRQ pendente

`arm_restore.c/.h`, `arm_restore_irq.inc` e `arm_restore_ptimer.inc` ligam os
planos já validados à aplicação de CPU, NVIC, SysTick e DWT. O preflight cobre
o arquivo inteiro, consistência de HARD/prioridades, intervalos, propriedade
do timer, níveis externos e política de serviços. A CPU só é escrita depois
dessas verificações. As pontes usam a unidade original completa do NVIC e do
ptimer; não copiam layouts privados nem alimentam loaders nativos com o arquivo.
O próprio relógio é traduzido para a origem atual, preservando global, bias e
instruções brutas. Memória e estado externo da placa não são restaurados.

É um caminho experimental para o SysTick na fila nativa. Recusa um binding
Core mesmo quando o timer está parado, mudanças nas linhas externas, serviços
arquiteturais/semihost/atomic pendentes e pedidos HALT/DEBUG/RESET. Só permite
os estados de retorno nativos sem ação pendente. Deslocamentos fracionários
de origem ainda retornam `-ENOTSUP`; aplicação na fila Core e a política mais
ampla de retomada continuam necessárias para o backend público completo.

**Rearme não pode mover o relógio dentro da transação.** O ensaio mostrou que
`icount_start_warp_timer` pode adiantar global imediatamente ao rearmar um timer
com a CPU em WFI. `lq_tcg_clock_hold_native_warp()` acrescenta holds aninhados,
com CPU viva e entrada/saída na dona sob BQL. A consulta é instalada na entrada
da função nativa pela composição da unidade aceita; fora do hold, o corpo
original continua funcionando. Kicks e notificações não são suprimidos. O hold
não substitui a exclusão de outros escritores. `lq_tcg_clock_publish_completed_single()`
publica o tempo own já concluído para a única CPU privada, em legado e racional,
sem cobrar instruções ou adiantar own. Resolve a fronteira estrita anterior
ao último ciclo concluído e exige tratar os eventos vencidos antes de retomar.

**Regressão de encerramento encontrada e corrigida:** depois de um SysTick
real gerar pendência, a quiescência retirava a conexão do NVIC sem baixar sua
antiga linha de CPU. HARD continuava ativo e a fibra não devolvia o controle
ao host. Agora `quiesce_devices()` baixa essa saída antes de desconectar e
recusa holds de relógio ainda abertos. O probe exige HARD e irq_line_state
baixos depois da retirada e exercita o hold com o gate já fechado e mapa
desregistrado, evitando uma recusa atribuída a outro guard.

O cenário `--restore-state --release-runtime` salva uma época de 375 ns com
SysTick e DWT ativos. Um intervalo em voo de 16 ciclos é preparado pela API
nativa do ptimer (setup explícito de componente, não escrita guest em CVR).
O prazo original é 1.375 ns. A identidade na mesma época passa após alterar
CPU, NVIC, timer e DWT. São recusados arquivo malformado, pedido de reset,
prioridade fixa inválida, intervalo inconsistente, DWT inválido, nível GPIO
diferente, binding Core e deslocamento fracionário; a saída permanece intacta.

Após executar duas instruções da IRQ externa, global é publicado em 500 ns.
Restaurar a época anterior preserva raw/RAM, volta os ciclos da API a seis,
traduz o prazo a **1.500 ns** e DWT.since a **500 ns**. A IRQ é pulsada de novo
e as duas instruções anteriores são realmente reexecutadas. Portanto o teste
termina com **17 instruções**, e não apresenta as 15 originais como se nenhum
trabalho tivesse sido repetido. Os MMIO são **250/312/937/1.000 ns**, conforme
o oráculo de 16 MHz e os dois ciclos adicionais; o relógio global não retrocede.

O reset de energia posterior cancela o timer corretamente. Para testar nova
aplicação depois desse reset, o ensaio alinha a CPU em WFI ao próximo ciclo
inteiro de ns (1.125 ns), sem cobrar instrução, e restaura outra vez. O deslocamento
é **750 ns** e SysTick dispara realmente em **2.125 ns**, publicando pendência
15/HARD e COUNTFLAG. A leitura nativa de DWT retorna **139 = 123 + 16 ciclos**.
Só então a quiescência e todo o encerramento CPU/grafo/backing/RCU/TCG prosseguem.
O observador permanece em zero chamadas de load nativo.

A campanha `arm-core-state-campaign.json` reúne treze casos em ambos os modos:
normal, sem semeadura final de debug, nove controles e as regressões CPU-only e
disabled. Os controles retiram NVIC/timer/DWT, permitem binding/fração, escrevem
cedo, ignoram a suspensão de warp ou o hold na retirada, ou deixam a IRQ antiga
alta. Os cenários completos têm **10.418/10.416 verificações** em legado/racional;
sem a semeadura, sete a menos por modo. Os arquivos anteriores permanecem:
as primeiras observações registram o warp automático e o teste que esquecia
o cancelamento pelo reset. A sexta preserva o timeout real após a IRQ. A quinta
só tem metadados do timeout legado, porque o driver antigo não preservou seus
streams; isso não é evidência de localização nem de binding de fonte. O driver
agora captura timeouts e seus streams, sem aceitá-los como controle detectado.
As fontes exatas das observações completas ficam congeladas no arquivo da campanha.

**Objetivo ainda aberto:** timer Core e origem fracionária no load agregado,
demais serviços/filas externas, backend público, rollback/recriação e integração
do MCU por descritor no Core. As outras etapas originais, 247 pendências da
auditoria e aceites globais de 1,00x a 3,00x/Livre para MCU/FPGA/CLP continuam
preservados. Não há promoção da composição experimental para produção.

### 20/12/2026 — estado próprio do ptimer ligado à fila Core

`ptimer_snapshot.h/.inc` acrescentam captura e aplicação de um registro numérico
próprio para o ptimer já ligado à fila Core. A implementação é composta depois
da unidade original completa do ptimer e de `ptimer_core.inc`; não duplica seu
layout privado nem usa o loader nativo. O registro inclui contador, período,
política, intervalo em voo, prazo Core e testemunhas da transformação de relógio.
As testemunhas preservam a fase mesmo com origem fracionária de nanossegundo.
O guard antigo de VMState continua recusando save/load enquanto houver binding.

A aplicação exige a mesma fila, dona/BQL, ausência de transação ou despacho,
um binding íntegro e um novo mapeamento fornecido pelo chamador. O tempo da fila
não retrocede: somente o domínio lógico do timer volta à época capturada.
Validação sem aplicação e recusas preservam timer, route, heap e notificações.
A reserva garante capacidade; o agendamento é a última operação falível antes
de publicar os campos e o host. A notificação `changed` ocorre uma vez depois.
Rotas em falha e intervalos sem progresso ou com overflow são recusados.

O evento restaurado recebe uma sequência nova, como qualquer rearme. Outros
eventos empatados preservam sua ordem relativa; a sequência antiga é apenas
diagnóstica. Isso não restaura a posição histórica do timer numa fila inteira.
Uma restauração agregada de todas as fontes ainda precisa tratar essa política.
O host/mapeamento fornecido deve continuar vivo e suas funções devem ser puras
e afins no domínio validado; a API não aceita callbacks arbitrários de arquivo.

`test_tcg_ptimer_snapshot.py` usa um diretório novo por observação e substitui
somente o objeto original de ptimer, mantendo os demais objetos aceitos. Confere
inventário, EXE/DLL, objetos antes/depois, mapa de link e fontes congeladas desde
antes da compilação. O executável usa `-M none`, não instancia STM32 nem executa
instruções guest. São callbacks reais do ptimer e a fila real do Core, com um
relógio lógico controlado; legado/racional são configurações do ensaio, não
prova de retomada de CPU nesses modos.

O teste captura em **10.875 ps**, com origem de **500 ps** e fase de **375 ps**.
Depois de avançar a fila a **31.250 ps**, traduz a origem por **20.375 ps** e
restaura o prazo de **70.500 ps** para **90.875 ps**, preservando os **59.625 ps**
restantes. Dois eventos na fila precedem o restore e outro é inserido depois:
a ordem observada é **A, B, timer, C**. Os períodos seguintes são conferidos
numericamente, incluindo a política SysTick e período fracionário de 3 MHz.
Timer parado também é restaurado com sequência esgotada, mantendo sua reserva,
e depois dispara uma única vez ao ser iniciado em modo one-shot.

A campanha `arm-core-bound-campaign.json`, verificada por
`analyze_ptimer_snapshot.py`, registra **626 verificações por configuração**,
quatro cenários e quatro controles detectados em ambas: omissão de campo,
escrita antes da validação, fase ignorada e notificação omitida. A análise
congela também as fontes exatas das observações anteriores. Recusas incluem
versão/política/intervalo inválidos, origem/fase/fila/prioridade incompatíveis,
overflow da sequência, outra thread, falta de BQL e transação/despacho ativos.

**Próxima integração ainda aberta:** este registro de componente precisa entrar
no formato e no preflight/aplicação agregados de CPU/NVIC/SysTick/DWT/relógio.
O load agregado anterior continua recusando binding Core e origem fracionária;
não se declara essa etapa encerrada pelo teste isolado. Fila inteira, serviços
externos, rollback/recriação, backend público, integração por descritor e as
demais etapas originais permanecem pendentes. As **247 pendências de auditoria**
e os aceites globais de **1,00x a 3,00x/Livre para MCU, FPGA e CLP** não mudam.

### 20/12/2026 — arquivo agregado com timer Core e domínio lógico do DWT

O save agora produz **v3 quando SysTick está ligado ao Core**, mantendo o
formato **v2 para a fila nativa**. A seção própria de SysTick contém controle,
campo legado e o registro numérico do timer, com **112 bytes big-endian**,
versão e quatro bytes reservados. Não inclui ponteiros nem padding de structs.
O envelope, os decoders de CPU/controladores e o plano temporal reconhecem os
dois formatos; não usam load nativo. As frequências/modelo continuam validadas
no envelope. Clocks com mul/div não padrão são explicitamente recusados no v3.
No v3, timestamps do timer e DWT permanecem no domínio lógico salvo; o prazo
de despacho é planejado separadamente em ps. Não se aplica o deslocamento
inteiro de ns aos campos históricos como no caminho nativo.

`arm_dwt_clock.c/.h` liga as leituras de tempo da unidade original completa do
DWT ao mesmo binding lógico do SysTick. Sem binding, usa o relógio nativo.
Isso é necessário porque restaurar somente o timer deixaria DWT contando desde
a antiga origem global, gerando ciclos indevidos. A ponte usa a dona/BQL e o
mesmo caminho monotônico/fail-stop do ptimer. Binding e unbinding exigem que o
chamador mantenha uma época comum; esta ponte não oferece por si só uma troca
automática de domínio de todos os dispositivos.

O save recusa fila Core desalinhada da fronteira global e um DWT originado no
futuro lógico. O decoder verifica relógios/política SysTick, limites de 24 bits,
causalidade, testemunhas afins de 1 ns = 1.000 ps, intervalo e prazo pendente.
Os bytes reservados e tamanhos truncados são recusados preservando a saída.
O `lq_tcg_arm_restore()` nativo **recusa v3 antes de escrever**, inclusive se o
timer já estiver desligado da fila Core. Assim ele não trata timestamps lógicos
como timestamps nativos enquanto a transação agregada específica ainda falta.

`--snapshot-bound --release-runtime` exercita save/decode na CPU privada real,
com prazo de **1.375.000 ps**. Uma amostra futura **sintética**, deslocada por
**62.500 ps**, produz o plano de **1.437.500 ps**, sem arredondar a origem a ns.
Uma etapa controlada avança a fila de 375.000 a 500.000 ps e restaura o domínio
do timer; as leituras reais de DWT são **123, 125 e 123**. Essa etapa não executa
CPU e deliberadamente deixa a fila fora da fronteira da CPU para conferir a
recusa de novo save. Não é apresentada como retomada agregada com timer Core.
Depois do unbind, a campanha anterior de restore **nativo** reexecuta a IRQ,
termina com 17 instruções/MMIO corretos e completa CPU/grafo/backing/RCU/TCG.

`arm-core-bound-archive-campaign.json`, verificado por `analyze_bound_archive.py`,
registra **10.571 verificações por relógio**. Quatro controles são detectados
nos dois modos: reservado ignorado, DWT fora do domínio, transação nativa
indevidamente permitida e fase ignorada. O builder anterior de snapshot também
recebe as composições de ptimer/DWT e passa **149.812 verificações por modo**,
incluindo os oráculos e formatos nativos anteriores. O ensaio usa diretório
separado com os membros dos arquivos thin preservados; a base aceita não muda.
As fontes exatas das cinco observações privadas e os suportes do ensaio anterior
ficam congelados no arquivo da campanha.

**Ainda pendente:** aplicar v3 numa transação única de CPU/NVIC/SysTick/DWT e
relógio, sincronizar a fila Core à CPU durante a retomada e verificar o disparo
real depois de restore fracionário. Este avanço conclui representação/decoding
e a ponte necessária do DWT; não encerra o load público, fila inteira, demais
serviços, rollback/recriação ou integração por descritor. Permanecem as etapas
originais, **247 pendências de auditoria** e os aceites globais de velocidades
para MCU/FPGA/CLP. Não há promoção de binários experimentais para produção.

### 20/12/2026 — aplicação agregada v3 e retomada real com timer Core

`arm_restore_core.c` implementa a transação experimental v3 para
CPU/NVIC/SysTick/DWT/relógio próprio. Exige uma única CPU privada Cortex-M4F,
fronteiras own/global concluídas e coincidentes, fila Core sincronizada e o
binding SysTick existente. O chamador fornece um novo mapeamento lógico afim,
com opaque vivo enquanto durar o binding. Mantém as recusas de serviços e
pedidos de controle não suportados e exige níveis externos já compatíveis.
Não lê callbacks de arquivo nem chama load VMState nativo.

O decoder produz planos próprios antes da escrita. A perna de CPU foi dividida
em validação do plano e commit sem parsing ou retorno de erro. O agendamento do
timer reservado é a última operação que admite recusa; só então são aplicados
CPU, campos SysTick/DWT, relógio próprio e NVIC. A notificação `changed` fica
suspensa até todas as pernas terminarem. O hold aninhado impede warp síncrono
durante a transação. Recusas preservam CPU/controladores, route, heap e aviso.
Global, tempo da fila, icount bruto e RAM não retrocedem. Os timestamps do timer
e DWT voltam ao domínio lógico salvo, com a origem Core fornecida pelo chamador.

A identidade na mesma época usa o arquivo v3 inteiro como oráculo, após alterar
CPU, NVIC, timer e DWT. Apenas os oito bytes diagnósticos de sequência do evento
são normalizados na comparação: rearme recebe uma sequência nova por contrato.
Não se apagam campos funcionais para obter igualdade. Isso não representa a
restauração da ordem histórica de todas as fontes de uma placa.

O ensaio `--restore-core --release-runtime` captura a época de **375 ns**,
com prazo Core de **1.375.000 ps**, e executa uma instrução real da IRQ externa.
Na fronteira de **437.500 ps**, restaura a época anterior com deslocamento de
**62.500 ps**. O prazo passa a **1.437.500 ps** e a instrução é efetivamente
reexecutada. O teste termina com **16 instruções reais**, quatro MMIO em
**250/312/875/937 ns**, mantendo RAM e icount bruto. Entre slices, o probe publica
somente tempo concluído, serve a fila e limita o orçamento ao próximo prazo.
Não depende de avançar a fila artificialmente sem a CPU, como o ensaio de
representação anterior; esse ensaio continua preservado com seu escopo próprio.

O reset de energia cancela o evento mantendo o binding/reserva. Em WFI, um
avanço ocioso de um ciclo leva a fronteira a **1.062.500 ps**. Nova restauração
desloca a origem por **687.500 ps**; após mais 16 ciclos ociosos, a fila dispara
o callback SysTick real em **2.062.500 ps**. São verificados COUNTFLAG, pendência
15, HARD, novo prazo em **3.062.500 ps** e leitura nativa de **DWT = 139**.
O ensaio prova a pendência SysTick; não executa um handler guest de SysTick.
O binding continua vivo até a quiescência liberar seu timer/evento/reserva,
seguida de todo o descarte de CPU/grafo/backing/RCU/TCG.

A campanha `arm-core-v3-campaign.json`, verificada por `analyze_arm_core_v3.py`,
registra **10.476 verificações no legado** e **10.470 no racional**. Há dez
recusas preservando o estado: entrada v2, arquivo malformado, pedido de reset,
fase incorreta, falha do mapeamento, fila desalinhada, sequência esgotada,
nível externo incompatível, falta de BQL e trabalho CPU pendente. Sete controles
são detectados em ambos os modos: omitir CPU/timer/DWT, notificar cedo, escrever
CPU antes do preflight, ignorar sincronização e aceitar pedido de controle.
As regressões de restauração nativa (**10.418/10.416**) e de somente CPU
(**10.603 por modo**, incluindo as 45 recusas anteriores) também passam.
As dez observações completas mantêm fontes congeladas e a base aceita intacta.

**Objetivo maior ainda aberto:** a aplicação v3 está aceita somente neste
perfil privado e nestas regras de fronteira/mapeamento. Fila inteira e fontes
externas, retomada mais ampla de serviços, múltiplas CPUs/placas, rollback e
recriação, tabela/backend públicos e integração do MCU por descritor no Core
continuam necessários. Também permanecem as demais etapas originais, as
**247 pendências de auditoria** e os aceites globais **1,00x a 3,00x/Livre** para
MCU/FPGA/CLP. Não há promoção para produção nem declaração de conclusão global.

### 21/12/2026 — parâmetros da CPU por descritor, antes da criação pública

A construção privada ainda recebia modelo, frequência, quantidade de IRQs e
bits de prioridade fixados pelo chamador de teste. `arm_core_chip.c/.h` agora
validam esses dados de uma imagem compilada e os aplicam à CPU/core devices
reais. O arquivo não fornece um nome QOM arbitrário: somente o perfil próprio
`cortex-m4f` com arquitetura `armv7em` é mapeado à implementação suportada.
O descritor `cortex-m4f.xml` usa esse nome da API própria e declara quatro
bits de prioridade, em vez de depender de uma constante oculta no bootstrap.

O **formato de chip v3** acrescenta um quinto word ao registro CPU, com
`priority-bits`. O leitor C aceita v1/v2/v3; registradores v3 mantêm o layout
de dez words do v2. O compilador conserva **v2 como padrão** para integrações
anteriores e oferece `--format 3` explicitamente. v1/v2 continuam com quatro
words CPU e não transportam a prioridade. Zero significa metadado ausente,
nunca um valor de hardware presumido. A construção nativa nova recusa essas
imagens antigas e perfis incompletos; os outros consumidores anteriores
continuam podendo lê-las.

`lq_chip_cpu_config()` valida a imagem inteira e copia strings limitadas e
números para armazenamento próprio, sem alocação, XML ou ponteiros retidos.
A ponte nativa verifica modelo/arquitetura e limites do NVIC antes de alterar
o grafo. Recusas preservam a saída e deixam o objeto fresh descartável.
O esquema XSD permite o atributo opcional; o compilador/leitor revalidam seus
limites numéricos. Os quatro XMLs da hierarquia passaram também pela validação
de esquema do .NET. A API do leitor tem linkage C para consumidores C++.

A primeira tentativa de link revelou que o objeto TLB da base aceita já
embute uma cópia anterior do leitor próprio v2. O novo consumidor de perfil
é compilado com prefixo de símbolos `lq_tcg_profile_chip_`; o leitor antigo
permanece intacto. Não se permite definição duplicada nem se substitui o TLB
para contornar o conflito. O mapa de link confere a presença separada dos
dois leitores. As tentativas de link falharam antes de executar o ensaio;
não são apresentadas como observações de runtime com fontes congeladas.

O perfil de referência cria a CPU com **16 MHz, 96 IRQs externas e 4 bits** e
passa a restauração v3 com binding Core e o encerramento completo anteriores.
Uma **variante sintética**, criada apenas para testar os parâmetros, usa
**8 MHz, 128 IRQs e 5 bits**, sem código nativo novo. A frequência e os campos
do NVIC são conferidos nos objetos reais. A execução das mesmas 15 instruções
sem replay passa com MMIO em **500/625/1.625/1.750 ns**, conforme os ciclos a
8 MHz. Ela não é um segundo STM32 ou um modelo de chip validado. Alterar esse
clock nominal de teste também não implementa os fatores de velocidade do
produto: estes continuam separados do tempo virtual dos dispositivos.

`arm-core-profile-campaign.json`, conferido por `analyze_arm_core_profile.py`,
registra **10.502/10.496 verificações** no perfil de referência em legado/racional
e **10.306 por modo** na variante. Cinco controles são detectados nos dois
relógios: fixar clock, IRQs ou prioridade, aceitar formato sem topologia e
alterar o grafo antes da validação. Os dez testes standalone passam, incluindo
**30.520 verificações** de cópia/truncamento dos três formatos e uma chamada
C++ ligada à biblioteca C real. O log CTest é preservado com hashes observados
após o ensaio; não é anunciado como congelamento pré-compilação. A campanha
nativa congela fontes, XMLs originais/gerados e imagens antes de compilar, e
preserva separadamente as observações anteriores ao guard de linkage C++.

**Continua pendente:** registrar o backend TCG completo na tabela pública,
conduzir seu create/destroy pelo runtime, rollback/recriação, construção do
MCU e periféricos por descritor, SVD e o segundo chip real. Este passo fornece
os parâmetros ao bootstrap privado; não expõe um create público parcial nem
declara a etapa 9 concluída. A base aceita e os binários de produção permanecem
iguais, assim como as **247 pendências de auditoria** e os aceites globais de
**1,00x a 3,00x/Livre para MCU/FPGA/CLP**.

### 21/12/2026 — contador periódico próprio no Core privado

Acrescentados `engine/cpu/tcg/ptimer_owned.c/.h`, usados somente com
`test_tcg_arm_core.py --owned-ptimer`. O contador conserva a interface exigida
pelo SysTick e pelas pontes de snapshot/restore, mas tem estado privado próprio
e cálculo de duração em 128 bits. O cabeçalho é instalado em um overlay isolado
do ensaio, evitando sobrepor outros cabeçalhos da base aceita. O objeto nativo
`hw_core_ptimer.c.obj` é retirado do link experimental.

A primeira implementação passou nos testes básicos depois de corrigir o
arredondamento, mas divergiu em transações com várias escritas e callbacks.
O teste adicional revelou que o getter continua observando o prazo antigo
até o commit; alterar período e contador não deve reancorar esse prazo antes
da hora. A política de permanência em zero também depende de contador/limite,
modo periódico e instante do último disparo. Essas diferenças foram corrigidas.
As observações com falhas permanecem preservadas, com fontes congeladas.

`2026-12-21-arm-core-ptimer-campaign.json`, conferido por
`analyze_owned_ptimer.py`, registra:

- **576 casos básicos aprovados**, em processos isolados;
- **144 cenários adicionais**, com **4.311 linhas idênticas** à referência;
- três controles detectados: perda de fração (48 falhas), arredondamento
  incorreto (168 falhas) e atualização antecipada do prazo (trace divergente);
- Core real com construção por descritor, restore v3, IRQ, DWT e encerramento
  RCU/TCG: **10.502/10.496 verificações**, legado/racional, **16 instruções**.

Os testes básicos reutilizam o contrato upstream e sua fila/relógio mock; o
trace adicional usa somente a API pública. Houve consulta à documentação,
testes e implementação de referência para compatibilidade. Não se afirma
clean room nem conclusão jurídica de licença. O inventário original marca
os arquivos ptimer para revisão; este experimento não altera esse inventário.

**Pendente antes de substituir na produção:** extremos de período/contador,
limitação de frequência sem icount/qtest, diferenças de arredondamento em
intervalos muito grandes, migração nativa geral, estágio/build da biblioteca
completa e auditoria das dependências restantes. As **247 pendências** não
diminuíram. A tabela pública TCG, rollback/recriação, demais dispositivos e
aceite global das velocidades continuam pendentes. Fatores de velocidade
mudam a relação tempo virtual/tempo real, mantendo timestamps e ordem dos
gráficos, para MCU/FPGA/CLP; não mudam o clock nominal do chip.

### 21/12/2026 — limitador do timer e contadores grandes

A campanha `arm-core-ptimer-wide-campaign.json`, conferida por
`analyze_owned_ptimer_ranges.py`, amplia o contador próprio anterior. Foi
reproduzida uma divergência sem icount/qtest: o contador aplicava o mínimo
de 10 us ao prazo final. A interface de referência reduz a frequência por
um período inteiro efetivo, com truncamento, antes de calcular o prazo e
a leitura. Por exemplo, sete períodos efetivos de 1.428 ns dão 9.996 ns,
não 10.000 ns. O cálculo e o getter foram corrigidos juntos.

Outra divergência apareceu com contagem fracionária longa: a divisão exata
de 128 bits podia produzir um contador diferente do arredondamento
conservador da interface nativa, entrando indevidamente no período zero.
O getter agora quantiza o divisor para a precisão observável dessa interface,
mantendo os produtos de duração e a checagem de overflow em largura ampla.

Resultados com fontes congeladas antes do build/execução:

- **144 cenários sem icount/qtest**, **3.385 linhas idênticas** à referência;
- **240 cenários grandes**, **1.921 linhas idênticas**, incluindo contadores
  inteiros até 2^52 e frequências fracionárias em faixas representáveis;
- **576 casos básicos** e os **144 cenários/4.311 linhas** anteriores passam;
- controles que removem o limitador do getter ou a precisão conservadora
  produzem divergência e são detectados pela comparação completa;
- **oito checks da política própria de overflow**: duração/soma de origem
  fora de int64 não agenda prazo; o wrap acima de uint64 cancela o timer;
- restore **v2 e v3**, CPU real, dois relógios e encerramento RCU/TCG passam.

A matriz grande evita overflow assinado da multiplicação fracionária da
referência; os checks de overflow validam o contrato próprio, sem usar
comportamento indefinido nativo como oráculo. O aceite não cobre todo o
domínio de entrada. Restam intervalos sub-nanosegundo truncados a zero,
migração nativa geral, estágio/build da biblioteca completa e auditoria.
As observações divergentes anteriores são mantidas. Não há alteração nos
binários de produção, nas **247 pendências** nem no aceite global de velocidade.

### 21/12/2026 — timer próprio no produtor completo experimental

O contador próprio deixou de ser apenas uma composição isolada do ensaio de
CPU: `stage_mcu_ptimer.py` instala C/cabeçalho em uma **cópia independente** do
perfil MCU. O estágio valida todo o plano antes de escrever, recusa mudanças
desconhecidas, passa a reaplicação idempotente e oferece `--check` sem escrita.
A árvore aceita e seus binários não foram alterados.

O build novo revelou dois problemas de caminhos Windows nos geradores de
trace: nomes de grupo com o caminho absoluto e barras invertidas nas diretivas
`#line`. O estágio normaliza separadores em `trace/meson.build` e
`scripts/tracetool/backend/log.py`, conservando seus avisos existentes. Esses
arquivos não são anunciados como reimplementados. Os quatro destinos são
conferidos antes de qualquer gravação.

`build_ptimer_candidate.py` preserva manifestos e logs separados. O executável
completo passou as 1.026 tarefas da rodada de compilação. A composição DLL
precisou reconhecer `c_LINKER_RSP`, compilar `system/lqemu-dll.c` e conservar
`system/main.c`, que define `qemu_main/qemu_default_main`. A primeira DLL sem
exports foi recusada pelo Core; a tentativa seguinte sem main falhou no link.
Essas observações são mantidas, sem apresentá-las como aceite de runtime.
O produtor final está em outro diretório, com EXE/DLL e mapa próprios.

`arm-core-ptimer-producer-campaign.json`, conferido por
`analyze_ptimer_producer.py`, vincula **11.236 arquivos congelados**, binários,
logs e inventário. Os **682 objetos** têm fonte resolvido, sem entradas mais
novas que o objeto nem unidades extras sem dependências medidas. O objeto
Windows `version.rc_version.o`, antes sem origem no inventário, foi associado
a `version.rc` e às dependências observadas pelo Ninja; a serialização Make
usada pela ferramenta é explicitamente identificada como observação, não
como depfile emitido pelo compilador.

O firmware `ptimer-contract` verifica **oito casos de 32 IRQs SysTick por modo**:
duas rodadas, quatro recargas/fontes de clock, com DWT e reset do contador.
Pelo **Core real em fibra**, os modos legado e racional produzem linhas
**idênticas à referência**, e os períodos medidos ficam dentro de 128 ciclos
do período esperado. Esse teste passa pelo produtor completo, não pelo mock.

A auditoria de avisos da **candidata experimental** mede **1.401 entradas**:
**1.156 sem atenção e 245 pendentes** — 44 review, 139 inheritance-review,
56 generated-review e 6 review-expression. As duas entradas do timer passaram
a declarar GPL-3.0-or-later. A base aceita continua com **1.154/247**: não foi
promovida nem substituída. A aceitação experimental está limitada à campanha
do timer; não representa replay integral dos gates antigos ou aprovação
jurídica/de distribuição. Tabela pública TCG, migração geral, intervalos
sub-nanosegundo, rollback/recriação e aceites globais de velocidade seguem
pendentes, assim como o restante das etapas do LQEMU.

### 21/12/2026 — velocidades globais no CLP, FPGA e circuito misto

Conferido o caminho atual: `realTimeRate` pertence ao Scheduler do circuito,
não ao LQEMU. A dilatação de instruções MCU continua sendo opt-in legado
(`LASECSIMUL_ESP32_TIMING=realtime`), sem substituir o ritmo global. O seletor
já oferece cinco fatores e Livre; faltava ampliar a evidência para os demais
motores. Esta campanha acrescenta testes reais, sem alterar seus clocks ou
o código de pacing de produção.

`PlcSessionIntegrationTest.cpp` agora verifica **1,00x, 1,50x, 2,00x, 2,50x,
3,00x e Livre**, além de uma execução que muda entre todos esses modos, com
pausa e retomada em cada caso. Usa o worker PLC `hello` como processo real,
o Scheduler em sua worker assíncrona e o Signal Engine. Registra oito amostras
após scans de 100 ms; compara timestamp da amostra, timestamp aceito pelo
worker e saída do TON de 500 ms. As sete sequências são idênticas, sem usar
`runUntil()` para contornar o pacing durante a medição.

`FpgaComponentRealGhdlTest.cpp` usa GHDL e VPI reais, clock do circuito e
saídas combinacional/contador. Repete os mesmos seis modos e a troca ao vivo,
com oito amostras e pausa/retomada. Acrescenta também uma **sessão mista**:
saída combinacional do FPGA -> entrada física do PLC -> TON -> saída do
PLC -> entrada de confirmação do FPGA -> saída de eco. O contador FPGA,
scan PLC, saída TON e eco são amostrados no mesmo Scheduler. Os sinais
atravessam o circuito; não são resultados inseridos diretamente no teste.

`arm-core-global-speed-mixed-campaign.json`, conferido por
`analyze_global_speed.py`, vincula **449 fontes congelados**, binários
arquivados e os logs brutos. Passaram **21 execuções**, sete por domínio
(CLP, FPGA, misto FPGA/CLP), com **168 amostras registradas**. Cada sequência
preserva valores, timestamps e ordem em relação a 1,00x. No misto, os scans
continuam a cada 100 ms virtuais e o TON muda no sexto scan, após os 500 ms
desde a primeira entrada verdadeira; o eco é conferido 1 ms após cada scan.
O primeiro fixture misto foi recusado por ordem de portas incompatível com
a declaração VHDL; o log e seu manifesto são preservados. A ordem foi
corrigida no fixture, sem mudar o backend para fazer o teste passar.

**Limites deste aceite:** a taxa real alcançada não é medida nesta campanha.
Amostras são consumidores de teste dentro do Core, não o transporte completo
dos gráficos/webview. Não cobre MCU junto ao FPGA/CLP na mesma sessão,
áudio/DMA, sobrecarga de consumidores nem persistência integral dos gráficos.
Esses critérios continuam obrigatórios para o aceite global; também não
encerram as etapas do LQEMU nem alteram as contagens de auditoria de licença.

### 21/12/2026 — MCU, FPGA e CLP no mesmo circuito

O cenário anterior foi ampliado com um **STM32F405 real na DLL experimental**:
FPGA -> entrada física do PLC -> TON -> GPIO de entrada do MCU -> firmware
`mixed-gpio-echo` -> GPIO de saída -> entrada de confirmação/eco do FPGA.
O firmware usa SysTick para despertar e copiar PB0 para PB1; os resultados
não são injetados pelo teste. As três implementações compartilham a mesma
`SimulationSession`, o mesmo Scheduler e os fios do circuito.

`test_three_engine_speed.py` compila o guest e o teste nativo com os fontes
congelados, e lança **um processo novo por caso**. Isso evita apresentar
reutilização da DLL/global runtime como resolvida: o lifecycle de recriação
continua pendente. Usa `VNEXT_B`, fibra in-process e timing exato, com o
produtor completo de timer próprio da campanha anterior. A primeira tentativa
sem selecionar VNEXT_B foi recusada porque o MCU não avançou, mesmo com
progresso do circuito; essa observação permanece preservada.

`arm-core-three-engine-campaign.json`, conferido por
`analyze_three_engine_speed.py`, registra **14 execuções**: os seis modos
**1,00x/1,50x/2,00x/2,50x/3,00x/Livre** e uma troca ao vivo entre esses modos,
nos relógios **legado e racional**, com confirmação do relógio nos logs MCU.
São **112 amostras idênticas** à referência: contador FPGA, scan PLC, saída
TON, GPIO do MCU e eco FPGA, com timestamps e ordem preservados. A pausa
mantém o instante do Scheduler e a posição de pacing observada do MCU.
Cada caso confirma criação/finalização da fibra e junção da thread I/O.

Os scans continuam a cada 100 ms virtuais; o TON muda no sexto scan, após
500 ms desde a primeira entrada verdadeira. A coleta é feita **5 ms após
cada scan**, para observar o resultado propagado pela cadeia. Isto valida
os valores nesses instantes, não a fase exata de cada borda intermediária.
As regressões de CLP, FPGA e FPGA/CLP sem MCU também passam após a ampliação.
Fontes, firmware, logs e hashes dos binários arquivados vinculam a campanha.

**Continua pendente:** medir taxas sustentadas, testar o transporte completo
dos gráficos e consumidores sobrecarregados, áudio/DMA, outros MCUs e cargas,
propagação detalhada das bordas, recriação/unload e registro do backend TCG na
API pública. O teste usa a integração DLL/fibra existente com o timer próprio;
não conclui a migração para o novo motor nem o aceite global de velocidade.

### 21/12/2026 — aquisição do analisador após retorno do relógio

A revisão do caminho dos gráficos encontrou um defeito reproduzido no
`LogicAnalyzer`: depois de Stop/reinício com tempo menor, o predicado de
amostragem recusava pontos até alcançar o timestamp da execução anterior.
O teste novo falhou antes da correção, devolvendo dados da época antiga como
se fossem atuais. O log negativo e seu manifesto de fontes são preservados.

O analisador agora observa o relógio do **Core**, limpa o histórico ao detectar
retorno e aceita a primeira amostra da nova época, inclusive em t=0. Lotes de
fio podem repetir bordas antigas: isso não basta para declarar um reinício.
O teste cobre essa distinção, impedindo limpar uma captura válida ao receber
um lote atrasado. Restore escalar e troca de canais também limpam a captura
incompatível; o nível legado restaurado mantém a histerese.

Foram acrescentados contadores de amostras geradas, sobrescritas, limpas,
retornos de relógio e resets explícitos, além dos limites da janela. A soma
`geradas = retidas + sobrescritas + limpas` é conferida, incluindo cinco
sobrescritas de um buffer cheio. A API C++ de telemetria da Session entrega
esses contadores junto ao histórico, tanto parada quanto pelo snapshot da
worker pausada. O helper é comum a Oscope e LogicAnalyzer. **O payload V2 do
analisador e sua capacidade de 1.024 amostras não mudaram.**

`arm-core-instrument-epoch-campaign.json`, conferido por
`analyze_instrument_epochs.py`, vincula **449 fontes congelados**, binários
arquivados e os testes nativos `simulide_sources_meters` e
`logic_analyzer_vector`, ambos aprovados. O caso negativo anterior falha no
reinício; a correção passa com janela nova, counters, restore, troca de
canais, lote antigo e publicação assíncrona coerente.

**Limite importante para o requisito de velocidade:** com o intervalo padrão
de 50 us, 1.024 amostras cobrem cerca de **51 ms virtuais**. A 3x sustentados,
isso é cerca de **17 ms reais**, menos que o intervalo de pedidos de histórico
do painel. Esta correção não transforma o ring buffer em transporte sem perda.
Faltam expor/usar os contadores no caminho gráfico e implementar cursor/ack e
controle de fluxo, preservando todos os dados necessários quando o consumidor
atrasa. Aumentar apenas a capacidade não aprova Livre. As etapas e o aceite
global continuam abertos; as contagens de auditoria de licenças não mudaram.

### 21/12/2026 — retenção e controle de fluxo das séries no Core

O `SignalRecorder` agora aceita `lossless: true` na assinatura, com capacidade
mínima de cinco linhas. As linhas e os eventos gerados ficam retidos até a
confirmação explícita do consumidor. `getTelemetryFrame` entrega o lote, mas
**ler não libera espaço**. O novo IPC `acknowledgeSeries` recebe
`subscriptionId`, `generation`, `toSeq` e `nextEventSeq`, com limites exclusivos.
Geração errada, cursor regressivo ou dados ainda não entregues são recusados.
Confirmações repetidas são idempotentes. A extensão tem o método correspondente.

O Scheduler consulta a capacidade antes de avançar e também dentro de um
`runUntil` que contenha vários passos. Quando falta espaço, conclui o trabalho
do instante atual e aguarda sem avançar para eventos futuros. A fila de comandos
e os pedidos de telemetria continuam atendidos; confirmação e cancelamento de
assinatura acordam a worker. Cada consumidor tem sua própria retenção: confirmar
um não libera os demais. O tempo real gasto esperando não entra no tempo virtual
nem causa uma corrida de compensação ao retomar. A pausa do usuário é independente
e nunca é cancelada por uma confirmação.

O ring reserva espaço para a política existente de até quatro linhas no mesmo
instante. Um produtor que ignore a fronteira falha antes de sobrescrever dados
não confirmados. O journal de 1.024 eventos também é protegido: se estiver cheio,
uma nova edição de propriedade é rejeitada **antes de alterar o componente**.
Após confirmar o journal, a edição volta a ser aceita. Uma execução nova inicia
outra geração; confirmações antigas não podem liberar dados novos. Esse reinício
explícito descarta a geração anterior, como já ocorria na política de séries.
No caminho síncrono, `runUntil`/`step` podem retornar antes do alvo quando retidos;
o chamador deve escoar e confirmar os dados antes de continuar.

`arm-core-series-flow-campaign.json`, conferido por `analyze_series_flow.py`,
vincula **927 entradas congeladas antes do build**, archive de fontes e oito
artefatos nativos/JavaScript. Passaram `signal_recorder`, `scheduler`,
`simulide_sources_meters` e o novo `series_flow_ipc`, além da compilação da
extensão e dos **13 testes de CoreClient**. As seis execuções da Session cobrem
1,00x/1,50x/2,00x/2,50x/3,00x/Livre: cada uma entrega treze pontos em ordem com
buffer de oito linhas, sem lacunas e com timestamps idênticos. Cobrem dois
consumidores, pausa, troca de fator durante retenção, cancelamento e reinício.
O teste síncrono segura em t=30 apesar do alvo t=100, atende evento em t=30,
retém o evento em t=40 e só o executa após liberar o fluxo.

O IPC real confirma a retenção, a pausa e a entrega dos 1.024 eventos; a
1.025ª edição é rejeitada e o valor anterior permanece intacto. A primeira
tentativa do teste exigia incorretamente uma captura já no primeiro pedido de
telemetria em RUN: a API existente agenda essa captura e pode responder
"ainda nao publicada". O teste final repete somente esse erro transitório, com
prazo de dois segundos. O log e os fontes dessa tentativa, o erro inicial de
tipo TypeScript e a classificação CTest inicialmente ausente são preservados.
Os logs PowerShell mantêm seus bytes originais e BOM UTF-16; o analisador trata
essa codificação explicitamente. Core e QEMU aceitos, inventário e aceite nativo
anteriores conservam seus hashes.

**Limites do aceite:** o modo é opcional e os assinantes gráficos existentes
ainda não o solicitam nem confirmam lotes. O ring de LogicAnalyzer/Oscope não
foi convertido por esta mudança. Faltam integrar os consumidores finais,
confirmar após processamento, testar o fluxo em cenários mistos MCU/FPGA/CLP e
medir taxas efetivamente sustentadas. A política de amostragem e o limite de
quatro linhas por instante continuam iguais; não se promete registrar todos os
estados intermediários de um mesmo instante. Áudio/DMA, recriação/unload, TCG
público, demais etapas e aceite integral de velocidade continuam pendentes.
As contagens de auditoria de licenças não mudaram.

### 21/12/2026 — Scope confirma após processamento e corrige a primeira amostra do reinício

O painel do bloco **`sl.scope`** agora solicita a assinatura sem perda. O Host
mantém somente um lote pendente e só confirma o Core após receber do Webview
uma resposta com captura, lote, geração e os dois cursores correspondentes.
O sucesso de `postMessage` não é confirmação de processamento. Enquanto o
painel processa o lote, não são emitidas novas leituras daquela assinatura.
Uma resposta perdida provoca reenvio do mesmo lote; o buffer do painel trata
essa repetição sem duplicar pontos nem eventos. Uma falha de transporte da
confirmação mantém o lote pendente e permite repetir o ACK idempotente.

A janela grava os dados antes de confirmar, podendo agrupar as repinturas.
Congelar o desenho continua permitindo aquisição e confirmação. Limpar o
gráfico é uma ação explícita do usuário e preserva a continuidade dos cursores.
A compactação oculta de 50.000 linhas no Host foi removida deste caminho:
o limite nativo de 50.000 é capacidade de transporte, não duração máxima da
captura. Retenção/decimação só são aplicadas conforme os parâmetros de gravação
do bloco. Gravação sem limite continua consumindo memória crescente; não há
promessa de memória finita para um histórico ilimitado.

O registro de consumidores agora associa cada resposta às assinaturas que
originaram o pedido. Remover um consumidor impede que uma resposta antiga
atinja outro com o mesmo ID. O Scope guarda também a conexão Core que criou a
assinatura: fechamento/rebuild cancela o consumidor e libera a assinatura
naquela conexão, sem cancelar um ID reutilizado no Core novo. Mensagens de
capturas antigas são ignoradas. A assinatura só começa após a janela ficar
pronta; o escoamento durante pausa continua por confirmação de cada lote.

**Defeito nativo encontrado no teste integrado:** após Stop/Start, a geração
era nova, mas o gravador conservava a próxima posição da grade antiga; além
disso, um plano de sinais retido podia não receber avaliação estável em t=0.
O servidor anterior, arquivado e executado novamente, reteve em **24.000 ns**
onde o oráculo exigia **4.000 ns**, após cinco pontos de uma grade de 1.000 ns.
O teste anterior de geração verificava o novo ID/cursor, sem exigir o primeiro
timestamp: essa prova era insuficiente para detectar este defeito.

A geração agora reinicia a grade e sempre aceita seu primeiro ponto estável.
O início da execução agenda a avaliação em t=0 quando há plano de sinais.
O teste isolado também verifica a primeira leitura em t=1.000 ns, antes do
prazo de 2.000.000 ns herdado da geração anterior. A Session exige os dois
primeiros pontos do reinício em t=0 e t=1.000 ns. O teste integrado conserva
o oráculo original de retenção em t=4.000 ns e passa com a correção.

`arm-core-scope-flow-campaign.json`, conferido por `analyze_scope_flow.py`,
vincula **950 entradas congeladas**, archives e **31 artefatos nativos/JS**.
Passaram cinco suítes CTest e oito suítes JS selecionadas. Os testes exercitam
o adaptador emitido do painel e o handler emitido da janela, com DOM/gráfico
falsos; verificam os dados entregues ao desenho, sem inspecionar uma janela
VSCode ao vivo. A integração adicional usa `CoreApplication` nativo real,
IPC, CoreClient, controle de fluxo Host e buffer do painel. Nos seis modos
1,00x/1,50x/2,00x/2,50x/3,00x/Livre, entrega **90 pontos** com valores e
timestamps idênticos, cobre consumidor lento, troca de fator durante retenção,
pausa, resposta de ACK perdida depois da aplicação no Core, reenvio sem
duplicação e seis reinícios em t=0. O servidor anterior reproduz o defeito
sob o mesmo teste, como controle negativo. Logs iniciais de compilação e do
teste de conversão numérica (corrigido para tolerância de ponto flutuante)
permanecem preservados.

A alteração de inicialização também passou novamente pela cadeia real
**FPGA -> CLP -> firmware STM32 -> FPGA**, com **14 execuções e 112 amostras**
idênticas nos relógios legado/racional, incluindo os fatores fixos, Livre,
trocas ao vivo e pausa. Esse é um teste de regressão dos motores: o controle
de fluxo do Scope não foi ativado nesses casos mistos. Core/QEMU aceitos e
os artefatos de auditoria anteriores conservam os hashes.

**Ainda pendente:** converter o transporte de históricos elétricos de
LogicAnalyzer/Oscope, integrar outros consumidores, conferir o escoamento da
cauda ao parar, testar Scope/consumidor lento junto aos motores acoplados e
inspecionar a interface real. Fechar/reconstruir a janela encerra explicitamente
a captura corrente. Estes testes não medem taxa sustentada nem concluem
áudio/DMA, lifecycle/TCG público, licenças ou o aceite global das etapas.

### 21/12/2026 — aquisição elétrica aceita, épocas e prefixo fechado dos instrumentos

A investigação do transporte elétrico encontrou um defeito anterior ao IPC:
o **Oscope estava na lista de `postStep` limitada ao tick visual de cerca de
60 Hz**, usada por dispositivos como OLED/servo. Com intervalo de amostra de
1.000 ns, os primeiros 5.000 ns podiam continuar sem histórico. O servidor
anterior arquivado reproduz a falha no circuito real de teste, com fonte de
3,3 V, referência e entradas explicitamente ligadas. Não foi reduzida a
exigência de amostras em t=0/1.000/2.000/3.000/4.000/5.000 ns.

O Oscope agora tem aquisição própria **em cada passo estável aceito**, incluindo
t=0, respeitando `sampleIntervalNs`. Foi retirado do despacho visual limitado;
os demais dispositivos continuam nesse despacho. A leitura especulativa do
solver não grava histórico. O relógio observado é o do Core: um lote de fio
que já inclua instantes adiantados não deve, sozinho, fazer a passagem do Core
por um instante menor parecer um reinício. O teste cobre esse caso e o retorno
real do relógio, que continua iniciando outra época.

Os dois instrumentos agora expõem uma geração de captura, a sequência
cumulativa por instância e o limite exclusivo `sealedToSeq`. Oscope retém linhas
imutáveis; no **LogicAnalyzer a última linha pode ser atualizada por bordas de
fio dentro do intervalo de amostra**. Por isso, essa cauda fica fora do prefixo
fechado até entrar uma linha seguinte. Mudança de descritor/largura também
abre outra geração, evitando reinterpretar linhas antigas com formato novo.
Restore/reset vazio troca a geração sem reutilizar sequências. Os testes
conferem a atualização real da cauda, a estabilidade do prefixo fechado e o
bit 63 de um valor digital, preservado sem conversão para double.

O novo IPC **`getInstrumentHistory`** e seu método CoreClient recebem
`instanceId`, `generation`/`sinceSeq` opcionais, `maxRows` e `sealedOnly`
(verdadeiro por padrão). Devolvem o estado no layout binário original, tipo,
geração, faixa de sequência, prefixo fechado, limite disponível, `reset`,
`lost`, `more` e os contadores de aquisição. A geração detecta o reinício
mesmo quando o relógio já alcançou/superou o valor antigo. `lost` identifica
lacuna de linhas sobrescritas desde o cursor; não inventa amostras para tapá-la.
Com `sealedOnly=false`, a cauda é apenas uma prévia mutável. A garantia de
imutabilidade refere-se às linhas fechadas; o cabeçalho legado de leitura
imediata continua sendo uma leitura atual.

A captura de bytes e contadores passa pela fila da thread dona, inclusive
em pausa, sem cadastrar uma assinatura permanente de ring inteiro nos
snapshots de telemetria. Os componentes fornecem o tamanho exato do estado:
uma tentativa intermediária com buffer de 65.536 bytes falhava ao lotar o
ring, pois a ABI retorna zero quando a capacidade é insuficiente. Esse
servidor também foi arquivado e a falha foi reproduzida sob o teste final.
A paginação considera o orçamento **antes** de serializar e mantém a checagem
do tamanho final. No perfil compartilhado, o ring completo demandaria mais
de 1 MiB em JSON; o novo endpoint entrega a primeira página com **1.046.838
bytes** e `more=true`, dentro do orçamento original de 1 MiB.

`arm-core-instrument-cursor-final-campaign.json`, conferido por
`analyze_instrument_cursors.py`, vincula **951 entradas congeladas**, fontes
arquivados e **31 artefatos nativos/JS**. O relatório intermediário sem a
guarda de troca de descritor também é preservado; o verificador aceita
`--prefix` para conferir essa observação histórica. Passaram **dez suítes
CTest**, oito suítes JS selecionadas (incluindo os 14 testes de CoreClient),
os dois perfis desktop/compartilhado, **80 capturas coerentes em pausa** e
retomadas nos seis modos de velocidade em cada perfil. Estas retomadas
conferem grade virtual, dados e coerência; não medem taxa sustentada.

O caso de reinício lê novamente desde t=0, embora o novo relógio já esteja
além do último timestamp antigo. O caso de sobrecarga avança deliberadamente
sem escoar: acusa **1.817 linhas perdidas no Oscope e 8.985 no LogicAnalyzer**,
com conservação dos contadores. Isso valida a detecção, **não a prevenção da
perda**. Regressões adicionais passam no Scope com consumidor lento e nos
**14 casos MCU/FPGA/CLP**, com as 112 amostras esperadas nos relógios legado e
racional. Os binários aceitos e os artefatos de auditoria anteriores mantêm
seus hashes; as contagens de licenças não mudaram.

**Próxima integração ainda necessária:** os painéis elétricos continuam no
caminho legado. O novo endpoint é somente leitura; não confirma retenção nem
impede sobrescrita. Faltam adesão dos consumidores, registro/ACK, limite de
avanço e controle de fluxo dos produtores, além do fechamento da última linha
mutável ao parar. Lotes extensos de fio, áudio/DMA, escoamento final, cenários
mistos com os instrumentos ativos e velocidades efetivamente sustentadas ainda
precisam de aceite. Esta é a base para essa integração, sem encerrar as etapas
do LQEMU nem substituir o requisito de transporte sem perda.

### 21/12/2026 — fechamento da última linha digital ao parar

O LogicAnalyzer agora fecha a última linha adquirida quando a worker do
Scheduler termina. `sealedToSeq` alcança `toSeq` sem gravar outra linha,
alterar seu timestamp, trocar a geração ou duplicar dados. O consumidor que
já leu o prefixo fechado pode buscar a cauda com o mesmo cursor depois de
`stopSimulation`. Repetir Stop conserva a captura. Pause mantém a cauda
aberta para permitir Resume; não equivale a encerrar a aquisição.

Enquanto a captura está fechada, callbacks de aquisição e de fio não mudam
suas linhas. No início da execução seguinte, a sessão abre uma geração nova
explicitamente, inclusive quando a anterior terminou em t=0. A propriedade
dos bits recebidos por fio é liberada para não mascarar a solução da nova
execução. Essa transição contabiliza os dados limpos, sem inventar um
`clockRewinds`: o teste de retorno real do relógio continua separado.

O controle negativo executa o teste IPC novo com o Core anterior: havia
seis linhas adquiridas, mas somente cinco continuavam confirmáveis após
Stop (`5 !== 6`). A campanha `arm-core-instrument-stop-campaign.json` e
`analyze_instrument_stop.py` vinculam fontes congeladas, binários arquivados
e logs brutos. A observação intermediária preserva duas expectativas antigas
que falharam por exigir `clockRewinds=1` no reinício explícito; a versão final
exige a geração nova, a conservação dos contadores e a coerência do snapshot.

A revisão final passou **nove testes CTest**, oito suítes JS (incluindo os
14 testes de CoreClient), IPC real nos perfis desktop e compartilhado,
80 leituras coerentes em pausa e retomadas nos seis modos em cada perfil.
O Scope manteve os seis casos de regressão. O relatório confere **951
entradas congeladas e 29 artefatos nativos/JS arquivados**; os cinco hashes
de produção/aceite preservados permanecem iguais. Esses testes conferem dados
e ciclo de vida, sem medir velocidade sustentada.

Este fechamento permite ler a cauda nativa após Stop; **não implementa o
escoamento confirmado até a Webview**. O painel elétrico ainda precisa
adotar o protocolo, confirmar os dados processados e participar da retenção.
Continuam pendentes o limite de avanço antes da sobrescrita, a adesão durante
uma execução com orçamento de MCU já concedido, lotes extensos de fio e os
cenários mistos com os instrumentos ativos. Não há novo aceite de taxa
sustentada, áudio/DMA, integração pública TCG ou licenciamento nesta alteração.

### 21/12/2026 — painel elétrico com cursor confirmado e retenção após Stop

As janelas flutuantes dos instrumentos nativos agora usam
`getInstrumentHistory`, com páginas de até 1.024 linhas fechadas. Cada captura
tem UUID próprio e cada lote tem geração, faixa de sequência e identificador.
O host mantém um lote pendente: sucesso em `postMessage` não avança o cursor.
Somente `historyProcessed`, emitido depois de a Webview validar e armazenar
as linhas, libera a próxima página. Reenvios usam o mesmo lote; recibos
antigos, de outra captura ou com outro limite não consomem dados novos.

O buffer do painel conserva as linhas da captura sem o corte silencioso de
4.096 amostras do caminho anterior. Congelar o gráfico suspende o desenho,
mantendo aquisição e confirmações. A renderização pode juntar atualizações
em um frame; os dados armazenados não são reduzidos por isso. A prévia do
canvas recebe cada página processada. Plugins e o canvas sem janela
flutuante continuam no caminho legado.

No LogicAnalyzer, os valores continuam decimais textuais até a exportação.
O desenho do barramento e do bit baixo também usam o valor inteiro, sem
passar por double para extrair bits. O teste da janela confere o valor
`0x8000000000000001`, os bits 63 e 0 no VCD, nomes de canais e separadores
de linhas reais no CSV/VCD. Antes da primeira solução, o analisador ainda
não tem descritores; o fluxo espera essa aquisição em vez de confirmar um
layout vazio como se fosse definitivo. O decoder reconhece LAV2 pelo
cabeçalho quando o catálogo ainda não chegou, além de validar limites de
leitura. A observação negativa arquivada falhava nos dois perfis justamente
nesse caso, tentando ler o formato antigo além do buffer.

**Stop também reconstruía as instâncias do Core.** Por isso, fechar a cauda
nativa não bastava: a reconstrução podia apagá-la antes da próxima consulta.
Agora, antes de remover componentes, o host copia as páginas finais dos
consumidores ativos. Essa cópia é limitada pelo ring nativo, preserva o lote
que já estava pendente e espera apenas leituras IPC, sem esperar o recibo
da janela. O fluxo continua servindo a cópia após a remoção da instância.
Enquanto Stop está pendente ou a simulação permanece parada, o painel não
se liga prematuramente à instância reconstruída. Um novo Run abre outra
captura, inclusive se o identificador nativo for reutilizado. Fechar/reabrir
ou recarregar a janela também inicia outra captura.

`arm-core-electrical-panel-final-campaign.json` e `analyze_electrical_panel.py`
vinculam fontes congeladas, módulos emitidos, HTML e o servidor Core nativo
arquivado. Os testes incluem o adaptador real do painel e o script HTML em
VM com DOM simulado, além de IPC com processo Core real; não equivalem a
um aceite visual manual no VS Code. O teste do buffer retém 9.216 linhas e
confere rejeição sem alterar os dados anteriores. O teste nativo atravessa
decoder, fluxo e buffer, reenvia lotes, lê a cauda final, reinicia em t=0 e
remove os componentes antes da última confirmação.

A revisão final passou **doze suítes JS**, os testes de fluxo elétrico e
cursor nativo nos dois perfis de recursos e os seis casos do Scope. A
regressão de cursor também manteve 80 leituras coerentes em pausa e os seis
modos de velocidade por perfil. O relatório confere **961 entradas
congeladas e 37 artefatos arquivados**, incluindo HTML e o servidor nativo
reutilizado da campanha anterior. As **491 entradas nativas/fixtures**
permanecem iguais às desse servidor, assim como os cinco hashes preservados
de produção/aceite. Não houve recompilação nem alteração do backend nativo
nesta campanha.

O caminho novo requer um Core compilado com `getInstrumentHistory`; o aceite
e a promoção do executável de produção continuam pendentes.

**Ainda falta impedir a sobrescrita na origem.** O recibo desta alteração
avança o cursor de leitura do painel; não é ACK de retenção do Core. Uma
lacuna interrompe o fluxo e fica visível, sem fabricar linhas nem avançar
silenciosamente. O armazenamento contínuo da Webview ainda cresce em memória;
faltam orçamento/armazenamento durável e política explícita de gravação.
O limite de avanço e os produtores, adesão durante orçamento MCU já concedido,
cenários mistos com instrumentos ativos, escoamento entre capturas e os
aceites de taxa sustentada, áudio/DMA, TCG público e licenças continuam abertos.

### 21/12/2026 — teto explícito do consumidor no Core e no MCU

O Scheduler ganhou `setConsumerAdvanceLimitCallback`, separado do limite de
posição do guest e do pacing. O callback devolve um instante absoluto do Core,
sem folga de tempo real; `nullopt` deixa o caminho sem esse teto. A checagem
ocorre também dentro de `runUntil`, antes de escolher o próximo avanço. Um
passo grande não atravessa o prazo, os eventos do próprio instante continuam
acessíveis e um limite menor que o tempo já concluído não recua o relógio.
Em Livre, a restrição continua valendo. Mudanças de crédito acordam a worker
por `notifyAdvanceLimitChanged`; a espera mantém comandos e pausa acessíveis
e não tenta recuperar como atraso o tempo de parede gasto retida.

O callback deve ser instalado antes de iniciar a worker. É consultado na
thread dona, inclusive com o mutex do Scheduler adquirido: deve ler estado
do consumidor sem bloquear nem reentrar em métodos que tomem esse mutex.
`consumerAdvanceLimitNs` expõe o último valor consultado para a publicação
ao artefato. Sem callback instalado, o caminho permanece sem esse limite.

O limite anterior do Core não bastava para restringir a permissão dada ao
MCU. Além disso, os eventos suaves são deliberadamente excluídos de parte
do horizonte do guest para evitar sincronização desnecessária. Agora
`publishLockstepTime` recebe o teto do consumidor separadamente e limita os
horizontes de execução/entrada publicados, independentemente dessa otimização.
A conversão usa a origem de tempo do artefato e não retrocede o instante já
processado. `lockstepGrantedUntilNs` expõe o último horizonte anunciado em
tempo do Core; **isso não revoga permissões anteriormente concedidas**.

O teste síncrono solicita 1.000 ns e para em 37 ns; outro limite permite
61 ns, sem executar os eventos posteriores, e o caso de limite passado não
recua. O controle negativo arquivado remove somente a checagem interna do
passo: com o mesmo probe, chega a 1.000 ns e retorna falha. A versão normal
para em 37 ns. Os testes de worker cobrem os seis modos, retenção inicial
em t=0, dois avanços autorizados, comandos atendidos durante a espera,
liberação durante pausa sem executar o artefato e Stop sem travamento.

O novo `--consumer-fence` do teste misto mantém MCU/DLL em fibra, FPGA/GHDL e
CLP reais nos instantes **50 ms e 250 ms**. Em cada ponto confere Core, guest
e horizonte anunciado, atende uma alteração de propriedade e verifica pausa
antes de liberar o próximo trecho. Ao final, o firmware é encerrado enquanto
o Core está retido em **805.000.001 ns**, com limite de dois segundos reais
para a operação e sem avançar o relógio. Passaram os **14 casos** nos dois
relógios, seis velocidades e mudanças de taxa, somando **28 retenções e 14
encerramentos durante retenção**. As **112 amostras** são exatamente iguais
às da matriz de 14 casos sem teto, executada separadamente.

`arm-core-consumer-horizon-campaign.json` e `analyze_consumer_horizon.py`
vinculam **962 entradas congeladas**, fontes/artefatos dos controles e
**47 binários/módulos/HTML arquivados**, além dos artefatos próprios das duas
matrizes reais. Passaram doze testes CTest e as regressões IPC dos instrumentos
nos perfis desktop/compartilhado, com os seis casos do Scope. As fontes JS
permaneceram iguais à campanha anterior; os dois arquivos alterados depois
do build/teste nativo inicial são somente o fixture misto e seu executor,
para acrescentar a checagem de encerramento retido. O código de produção
testado pelo conjunto CTest não mudou entre essas observações. Os cinco
hashes preservados de produção/aceite continuam iguais.

**Integração ainda necessária:** o teto ainda não está ligado a uma assinatura
de retenção dos instrumentos nativos; o painel continua confirmando apenas
seu cursor de leitura. Faltam registro/ACK de créditos, a barreira de adesão
que considere trabalho já permitido ao MCU, geração/reset dos consumidores
e tratamento dos lotes de fio que tragam instantes futuros. Os testes do MCU
usam os prazos alinhados de 50/250 ms; não são aceite geral de quantização
subciclo, outros transportes, áudio/DMA ou captura nativa sem perda. Também
não renovam aceite de taxa sustentada, integração TCG pública, promoção do
executável de produção ou licenças. Esta alteração fornece o teto necessário
para essa integração, mantendo essas exigências em aberto.

### 21/12/2026 — créditos de retenção dos instrumentos nativos no backend

O teto do consumidor agora recebe os créditos de assinaturas nativas do
Oscope e do analisador lógico. O protocolo acrescenta
`subscribeInstrumentHistory`, `readInstrumentHistory`,
`acknowledgeInstrumentHistory` e `unsubscribeInstrumentHistory`.
`getInstrumentHistory` continua sendo uma leitura sem retenção. A assinatura
começa pendente; torna-se pronta em um quadro aceito que tenha amostras, com
sequência inicial explícita. Não promete guardar dados anteriores a esse
início, nem bloqueia a inicialização de um instrumento ainda vazio. Ao aderir
a um ring cheio, deixa uma posição livre para aquisição no mesmo instante.

Ler ou reenviar páginas não libera posições. A confirmação precisa pertencer
à assinatura e à geração e não pode ultrapassar o prefixo efetivamente
entregue. Confirmações repetidas são aceitas; regressivas, antecipadas ou de
outra geração são recusadas. Entre vários leitores, o menor cursor confirmado
determina o teto do produtor. Uma guarda no modelo recusa sobrescrita de
linha protegida e aquisição com timestamp posterior ao tempo atual do Core.
O cálculo limita também um `runUntil` grande, usando o teto já implementado.

Cada época reserva o tamanho máximo de seu estado em `scopeHistoryBytes` do
ResourceBudget; leitores da mesma época compartilham a reserva. Stop, remoção,
reset e mudança da cadência fecham a captura antes de destruir ou reinterpretar
seus dados. O snapshot fechado inclui a última linha digital, antes mutável,
e permanece legível pelo ID da assinatura após remover o componente. A última
desinscrição devolve a reserva. Uma nova assinatura usa outro ID; capturas
antigas ainda retidas continuam contando no orçamento. Isso limita a reserva
desse mecanismo, não estabelece um orçamento agregado de toda a aplicação ou
do armazenamento crescente da Webview.

A inspeção do roteamento existente mostrou que o SPI só publica seus fios
ao instrumento em `AcceptedStep`, recortados até o instante aceito. O I2C
também consome apenas as bordas até esse instante e retém as futuras em sua
fila. Esta alteração aproveita esse roteamento; não acrescenta uma segunda
fila nem considera essa inspeção um teste completo de tráfego futuro.

O teste IPC usa o processo Core real nos perfis desktop e compartilhado.
Dois leitores do analisador lógico retêm o Core em **1.023.000, 2.046.000 e
3.069.000 ns**. Durante a primeira retenção, os seis modos de velocidade
continuam sem autorização para avançar; comandos e pausa permanecem acessíveis.
Depois do Stop e da remoção dos componentes, ambos os leitores completam a
mesma grade de **3.070 timestamps**, igual à grade analógica correspondente,
incluindo a cauda final. Em outra captura, o Oscope sozinho retém exatamente
em **8.191.000 ns** e entrega suas **8.192 linhas**, sem lacuna.

O teste isolado cobre ainda múltiplos leitores, confirmação antes da entrega,
geração incorreta, repetição, orçamento, substituição de assinatura e fechamento
de captura vazia. O controle negativo altera somente a escolha do menor cursor
para o maior: falha nas duas verificações de proteção do leitor mais lento.
O probe normal retorna zero e o negativo retorna um.

Passaram **doze testes CTest**, **doze suítes JS**, as regressões IPC anteriores
nos dois perfis e os seis casos do Scope. A regressão conjunta de MCU/DLL em
fibra, FPGA/GHDL e CLP passou nas matrizes sem teto e com teto explícito:
**28 casos**, nos dois relógios e seis velocidades, incluindo mudanças de taxa;
as **112 amostras** coincidem exatamente. Essas duas matrizes não ativam
assinaturas nativas de retenção e não substituem o aceite misto com instrumentos
ativos.

`arm-core-native-retention-campaign.json` e
`analyze_instrument_retention.py` verificam **966 entradas congeladas**, os
arquivos/fontes próprios das duas matrizes e **997 artefatos arquivados**:
11 executáveis nativos, 985 módulos JS/HTML e o teste JS corrigido. O número
de artefatos arquivados não significa que todos esses módulos tenham sido
exercitados. As duas capturas de fontes do backend diferem apenas no teste TS;
os bytes nativos de produção permaneceram iguais. Os cinco hashes preservados
de produção/aceite também permanecem iguais.

A primeira versão do teste IPC drenava até o produtor móvel, permitindo ao
segundo leitor confirmar mais dados do que a rodada previa. Sua falha foi
preservada; a correção limita cada drenagem à sequência final da rodada, sem
alterar o backend. A primeira tentativa do probe não tinha o diretório das
ferramentas no PATH; a tentativa com PATH explícito passou. O primeiro analisador
também presumiu que os manifestos nativo e misto tinham exatamente os mesmos
arquivos auxiliares; os onze arquivos adicionais do fixture/firmware foram
verificados nos arquivos congelados próprios das matrizes.

**Ainda não concluído:** o painel de produção continua usando o cursor somente
de leitura. É necessário ligá-lo à assinatura e fazer o ACK nativo somente após
o recibo de armazenamento da Webview, com repetição, descarte e troca de cliente
corretos. Permanecem os testes mistos com instrumentos ativos, adesão durante
permissões já concedidas ao MCU, quantização subciclo, SPI/I2C futuro, outros
transportes, armazenamento durável e orçamento da Webview, áudio/DMA, taxas
sustentadas, TCG público, promoção de produção e as pendências de licença. O
objetivo integral das etapas 0–11 continua aberto; esta campanha valida o
backend de créditos e seu IPC.

### 21/12/2026 — confirmação nativa após armazenamento no painel elétrico

O painel elétrico de produção agora usa a assinatura de retenção, por meio de
`ElectricalHistorySubscription`; deixou de usar `getInstrumentHistory` como
fonte de sua aquisição nativa. `CoreClient` expõe inscrição, leitura, ACK e
cancelamento. O painel exige um Core que tenha esses novos verbos; os testes
usam `core_bootstrap_test --serve-core`, com o `CoreApplication` real. Não foi
promovido o executável de produção preservado.

A inscrição recebe uma chave de captura de até 128 bytes. Enquanto a assinatura
permanece registrada, repetir a chave para o mesmo instrumento devolve o mesmo
ID, sem criar outro leitor; usá-la em outro instrumento é recusado. O
cancelamento também aceita a chave, permitindo limpar uma inscrição cuja
resposta se perdeu. O SDK exige uma chave não vazia. A repetição de uma
inscrição existente não reinstala sua guarda em um componente novo que venha
a reutilizar o índice anterior.

O adaptador fica preso ao cliente Core e à chave originais. Uma inscrição que
termine depois do descarte do painel é cancelada nesse cliente. O cancelamento
aguarda a tentativa de inscrição e usa a ordem dos pedidos na mesma conexão
IPC; falhas temporárias são repetidas enquanto ela estiver conectada. Essa
ordenação está no processamento síncrono de pedidos de `IpcServer`, não numa
suposição de que um timeout desfaça uma inscrição já aplicada.

O fluxo só envia ACK nativo depois do recibo `historyProcessed`, emitido após
validação e armazenamento do lote na Webview. Uma falha de ACK conserva o lote
pendente e seu cursor; a repetição confirma a mesma faixa, sem precisar de
outro recibo do navegador e sem repetir o espelhamento. Post bem-sucedido,
leitura nativa e recibo antigo não liberam posições. A assinatura ainda
pendente de seu primeiro quadro aceito não é confundida com um esquema vazio.

No Stop, `freeze` copia as páginas finais para o cache finito da extensão,
incluindo o lote que ainda espera recibo. Só depois cancela a assinatura
nativa. O navegador pode terminar de armazenar esse cache após a remoção dos
componentes, sem outra leitura nem ACK ao Core. Isso transfere os bytes finais
para a extensão; não fabrica um ACK antes de o navegador processá-los. O teste
de reabertura cobre troca de cliente, reload e reutilização do ID no novo Run.
Uma ligação criada com a execução parada é substituída no primeiro Run, mesmo
que não tenha passado por `freeze`.

Uma captura nativa fechada por mudança de cadência/esquema é apresentada como
encerrada, inclusive se ainda não tinha descritores digitais. O usuário pode
reabrir o instrumento. Isso preserva a captura anterior; ainda não implementa
uma gravação contínua que una várias épocas automaticamente.

O novo teste atravessa o adaptador de painel emitido, em VM, o fluxo, o decoder,
o buffer de armazenamento e um processo Core real. Nos perfis desktop e
compartilhado, retém o produtor em **1.023.000, 2.046.000 e 3.069.000 ns**.
Sem recibo do navegador, repete o mesmo lote e continua retido nos seis modos
de velocidade. Injeta perda de resposta depois de a inscrição e o ACK terem
sido aplicados pelo Core e confere suas repetições. Os dois instrumentos
armazenam **3.070 timestamps**, com valores analógicos de 3,3 V e digitais de
um, incluindo a cauda recebida depois do Stop e da remoção nativa. Também
abre um instrumento vazio com o Core parado e comprova que o próximo Run usa
outra ligação e recebe seus próprios dados.

O controle negativo altera somente o JS do fluxo para confirmar a faixa ao
preparar o post. O mesmo teste observa **dois ACKs antes do armazenamento** e
falha na exigência de zero; o código normal passa. Os arquivos negativos,
binários e logs originais ficaram preservados.

Passaram **doze testes CTest**, **treze suítes JS** e **nove execuções IPC** na
revisão final: painel, cursor, fluxo elétrico e créditos nos dois perfis, mais
os seis casos do Scope. A regressão conjunta de MCU/DLL, FPGA/GHDL e CLP passou
novamente em **14 casos**, nos dois relógios e seis velocidades, incluindo
mudanças de taxa; as **112 amostras** são exatamente iguais às da campanha
anterior. Essa matriz continua sem assinaturas nativas de instrumentos ativas.
O adaptador do painel usa VM; o HTML é exercitado separadamente com DOM
simulado. Não é aceite visual manual no VS Code.

`arm-core-panel-retention-campaign.json` e `analyze_panel_retention.py`
verificam **969 entradas de fontes congeladas**, **1.002 artefatos da revisão
final** e os arquivos próprios da matriz e do controle negativo. As duas
revisões de frontend somam **1.993 artefatos arquivados**. Esses números
incluem módulos compilados que não foram todos exercitados pelas suítes.
Os sete arquivos alterados na revisão final são somente TS/fixtures da
extensão; o backend nativo e os onze executáveis arquivados permaneceram
iguais aos testados pelo CTest. O primeiro comando de recompilação final foi
executado na pasta raiz e falhou por caminho; o comando na pasta `extension`
passou. O log dessa tentativa foi preservado. Os cinco hashes de produção e
aceite anteriores continuam iguais.

**Próximos aceites:** instrumentos com retenção ativa no circuito misto de
MCU/FPGA/CLP, adesão durante trabalho já permitido ao MCU, tráfego SPI/I2C
futuro, quantização subciclo e outros transportes; remoção isolada durante
execução e gravação entre épocas; orçamento e armazenamento durável da
Webview; verificação visual, áudio/DMA, taxa sustentada, TCG público,
licenças e promoção de produção. A ligação painel–ACK avançou, mas as etapas
0–11 completas continuam abertas.

### 21/12/2026 — grade de aquisição e retenção no circuito MCU/FPGA/CLP

A primeira comparação de históricos completos encontrou uma diferença que os
oito marcos do circuito não mostravam. Com o mesmo produtor, firmware e fontes,
a referência digital tinha **7.399 linhas** e a execução com leitores atrasados
tinha **7.405**. O analógico era idêntico. Nos timestamps digitais compartilhados,
os valores também coincidiam; a diferença estava nos instantes de aquisição.
O analisador lógico só verificava se já tinham decorrido 100 µs no próximo
passo aceito. Um corte que alterasse esse passo por 1 ns podia adiar uma
amostra inteira e mudar a fase das seguintes.

O Core agora agenda a próxima aquisição nativa com um temporizador substituível
compartilhado entre Oscope e analisadores lógicos. Ele cria uma fronteira real
de passo aceito na cadência do instrumento; não arredonda nem inventa um
timestamp depois de adquirir o dado. O próximo prazo considera a última
amostra e o intervalo de cada instrumento. Alterações de propriedades ou de
participação atualizam o agendamento. O evento é Soft, sem introduzir uma nova
entrada Hard do MCU. Sem instrumentos nativos, o temporizador não é criado.

O início força a aquisição em t=0 quando necessário e o Stop limpa o
agendamento. O Oscope também passou a ter fechamento e reabertura explícitos,
como o analisador lógico: callbacks tardios de fio/amostragem não mudam a
captura fechada; um novo Run abre outra geração mesmo quando o anterior
terminou em t=0. O teste nativo cobre esse ciclo.

`NativeInstrumentCapture.hpp` acrescenta instrumentos reais ao circuito já
acoplado: contador FPGA de quatro bits, clock de 10 Hz, saída do CLP, GPIO de
resposta do STM32 e ACK combinacional do FPGA. Quatro canais analógicos e oito
digitais são exportados com seus timestamps. A referência copia os prefixos
fechados a cada 100 ms virtuais, antes da volta do ring. No modo com retenção,
duas assinaturas digitais independentes esperam o esgotamento dos créditos;
a assinatura analógica permanece ativa e sua grade é comparada integralmente.

Passaram **28 casos**, quatorze por modo, nos relógios legacy/rational, em
1,00x, 1,50x, 2,00x, 2,50x, 3,00x e Livre, incluindo mudanças de taxa. Todos
produziram os mesmos bytes de histórico: **8.051 amostras por instrumento**,
de **0 a 805 ms**, em passos de **100 µs**. São **450.856 linhas de instrumentos
comparadas**, além das **112.714 linhas** da segunda cópia digital. A igualdade
inclui timestamps e valores, não apenas contagem ou saída UART.

Os leitores atrasados provocaram **98 retenções**, sete por caso, em
**102,3; 204,6; 306,9; 409,2; 511,5; 613,8 e 716,1 ms**. Em cada retenção,
Core, posição do guest e horizonte anunciado respeitam o limite. Confirmar o
leitor rápido não libera o lento; uma propriedade é atendida durante a espera;
liberar ambos durante pausa não avança o circuito. Depois do Stop, os dados
finais continuam legíveis após remover os instrumentos.

Além da comparação entre modos, o analisador confere um oráculo independente:
o clock de 10 Hz, o contador VHDL em suas bordas de subida, a saída do sexto
scan de 100 ms do CLP, a resposta do MCU e seu ACK no FPGA. As tensões analógicas
correspondem aos níveis digitais, respeitando a tolerância elétrica de 1 µV.
Os **112 marcos** de cada matriz também coincidem.

Um controle com o executável Core anterior falhou como esperado: com passo
máximo de 5 µs e aquisição configurada para 1 µs, entregava apenas a linha
digital de t=0 no lugar das cinco linhas fechadas até 4 µs. O Core corrigido
passou esse mesmo teste nos dois perfis de recursos. Passaram novamente
**doze testes CTest** e **nove execuções IPC**, incluindo painel, cursor,
créditos e os seis casos do Scope. As **treze suítes JS** anteriores foram
reutilizadas após conferir que seus módulos emitidos não mudaram; o único
módulo JS alterado foi o fixture IPC desse controle de passo grosso.

A investigação inicial do Stop também ficou preservada. A referência tinha
sido lida enquanto o evento de pausa ainda estava terminando seu passo:
as **8.050 linhas analógicas existentes** ficaram byte a byte iguais e a linha
de **805 ms** foi acrescentada depois. A leitura de referência agora espera,
pelo mutex do Scheduler, que o tempo do último passo aceito corresponda ao
relógio atual. Com essa barreira, os estados antes/depois do Stop são idênticos.
Não se alterou o backend para esconder aquela linha final válida. Duas falhas
de compilação do novo fixture — horizonte opcional tratado como inteiro e uso
de uma fila privada — foram corrigidas e tiveram fontes/logs preservados.

`arm-core-mixed-native-capture-campaign.json` e
`analyze_mixed_native_capture.py` verificam **981 entradas congeladas**, cinco
revisões de fontes, os artefatos próprios das duas matrizes, os controles e
**1.002 artefatos correntes** arquivados. Os dados canônicos analógico/digital
também acompanham a evidência. O número de módulos arquivados não significa
que todos tenham sido exercitados. Os cinco hashes preservados de produção e
aceite anteriores continuam iguais.

**Limites do aceite:** STM32/ARM privado em fibra, FPGA/GHDL e worker CLP reais,
transporte VNEXT_B, assinaturas criadas antes da execução e cadência de 100 µs.
Os consumidores desta matriz são C++; o painel/Webview é verificado
separadamente pelos testes IPC. Ainda faltam adesão durante permissões já
concedidas ao MCU, SPI/I2C futuro, cadências subciclo e outros transportes,
remoção isolada em execução e gravação contínua entre épocas, orçamento e
armazenamento durável da Webview, taxa sustentada, áudio/DMA, TCG público,
licenças e promoção de produção. Esta campanha corrige a grade e valida a
retenção no circuito misto; não encerra as etapas 0–11.

### 21/12/2026 — adesão de instrumentos durante permissões já concedidas

O Core agora conserva a maior permissão efetivamente publicada para cada MCU
em lockstep, incluindo o avanço já provado pelo produtor. Publicar depois um
horizonte menor não apaga a concessão anterior. A consulta usa campos atômicos,
sem tomar o mutex de callbacks dentro do mutex do Scheduler.

Uma assinatura aberta durante a execução começa pendente. No passo aceito,
reserva posições suficientes para cobrir a diferença entre a fronteira já
emitida e a última amostra: arredonda essa diferença para cima pelo período
de aquisição. Só ativa a retenção se essa reserva couber mantendo pelo menos
a linha mais recente. Caso contrário, limita novas permissões e espera o
Core alcançar uma posição em que a reserva caiba. O cursor inicial identifica
o histórico efetivamente retido; não promete linhas antigas descartadas.
O diagnóstico IPC opcional `requiredUntilNs` identifica a fronteira considerada.

A matriz inicial revelou uma borda adicional: com aquisição de **125 ns**,
o Core ficou em **21.009.875 ns**, mas a MCU havia provado **21.009.877 ns**.
A CPU termina ciclos inteiros. Agora o Core pode alcançar esse trabalho já
emitido dentro do intervalo sem nova aquisição; alcançar a próxima amostra
protegida é rejeitado. Isso não acrescenta posições ao buffer, não fabrica
timestamps e não altera a cadência. As consultas continuam dispensadas quando
não há capturas ativas. O teste unitário aceita a recuperação de 2 ns e rejeita
a passagem pela próxima aquisição. Retirar a recuperação numa cópia isolada
faz esse teste falhar; retirar a reserva para concessões anteriores também
é detectado pelos testes de créditos.

**Aceite limitado da adesão:** quatorze processos novos, relógios legado e
racional, fatores 1/1,5/2/2,5/3/Livre e mudança de velocidade durante execução.
Uma MCU STM32 real já estava rodando antes da assinatura. A janela digital
de **127.875 ns** era menor que a permissão anterior de milissegundos, forçando
a espera com dados já adquiridos. Cada caso verificou dois leitores digitais,
o leitor lento mantendo a retenção, pausa/retomada, Stop, remoção e a cauda final.
Cada leitor recebeu **2.047 linhas digitais**, iguais byte a byte, na grade de
125 ns; o analisador independente verificou também **129.008 linhas analógicas**
com os níveis elétricos esperados. São 21 ciclos a 168 MHz, não uma prova de
aquisição subciclo. Os instrumentos são retunados em comandos separados e podem
ter fases diferentes; cada grade preserva sua própria origem e seus timestamps.

**Regressão do circuito completo:** repetidas as duas matrizes MCU/FPGA/CLP reais,
quatorze casos sem retenção e quatorze com retenção. As **8.051 linhas de cada
instrumento** continuaram iguais byte a byte à referência anterior em todos os
casos. Passaram as **98 paradas por retenção**, os oito marcos por caso e o segundo
leitor digital. Passaram novamente **doze testes CTest** e **nove execuções IPC**.
As **treze suítes JavaScript** passaram; após a correção nativa, seus resultados
foram mantidos mediante igualdade das fontes e dos 1.978 artefatos arquivados do
frontend. Esse total inclui arquivos auxiliares, não 1.978 módulos exercitados.

`analyze_native_admission.py` verifica a campanha. A evidência compartilhada está
em `2026-12-21-arm-core-native-admission-{campaign,evidence-index}.json` e no ZIP
de evidências da mesma campanha. O fechamento reúne **985 entradas de fontes**,
incluindo 48 dependências inalteradas já congeladas na campanha anterior. Foram
preservadas as tentativas falhas, os controles negativos, os logs brutos, as
capturas e os manifestos. O fechamento final do runner também evita tratar uma
asserção sem mensagem como ausência de erro. Os cinco hashes preservados de
produção e de aceites anteriores continuam iguais; não houve promoção de binário.

Este aceite cobre GPIO/Native no ARM privado em fibra e VNEXT_B, com a matriz
mista validada separadamente. Não conclui SPI/I2C futuro, outros transportes,
cadências subciclo, remoção isolada durante execução, gravação entre épocas,
armazenamento durável da Webview, taxas sustentadas, áudio/DMA, integração pública
TCG ou licenças. As contagens da auditoria de licença não mudaram. O objetivo das
etapas 0–11 continua aberto; a tabela pública de CPU e seu ciclo de vida seguem
necessários para a integração definitiva no Core.

### 21/12/2026 — transação de execução ARM sem par preparado pelo chamador

`arm_slice.c/.h` acrescenta `lq_tcg_arm_run_slice`: a dona entra entre pares,
fora da BQL, e a transação prepara, executa pelo resolvedor ARM existente e
fecha o contador nativo. O fechamento também ocorre quando há um serviço
nativo ainda não resolvido. Essa situação continua explícita e não é publicada
como um motivo de parada válido da API. Os contadores e o orçamento restante
ficam limpos antes do retorno. As recusas de entrada preservam a saída e não
preparam um par; o gate deve estar aberto e os objetos devem continuar vivos.

A retomada após um breakpoint expôs uma dependência do laço externo: commits
do espaço de endereços ainda estavam na fila de trabalho da CPU. O primeiro
ensaio chegava a um BusFault em `0x40000000` antes do callback MMIO. A transação
agora processa o trabalho admitido sob BQL antes da preparação, como exige o
protocolo nativo. O chamador exclui alterações de lifecycle, inclusive nesses
callbacks. O teste verifica a conclusão de um trabalho enfileirado antes de
executar; o controle que omite esse processamento é detectado nos dois relógios.
Não se alteraram as permissões do mapa nem os oráculos do firmware para aceitar
a falha. O diagnóstico de contexto MMIO fica no fixture, sem logging no backend.

**Comparação real, com o mesmo executável:** caminho preparado anterior e nova
transação, relógios legado e racional, um processo novo por caso. A CPU é criada
por descritor v3, a 16 MHz, com 96 IRQs/4 bits de prioridade, mapeamentos e timer
próprios. Os quatro casos passaram com **15 instruções**, quatro acessos MMIO,
IRQ, WFI e reset de energia. Os timestamps relativos MMIO foram os mesmos:
**250, 312, 812 e 875 ns**, derivados dos ciclos do programa a 16 MHz.

Cada caso novo verificou **nove transações**, uma preparação e um fechamento
por transação, sete recusas sem abrir par, serviço desconhecido explícito sem
instrução, orçamento zero acordado e duas vezes em WFI, breakpoint antes da
primeira instrução e recusa de reentrada pelo callback MMIO. Passaram também
as retiradas de dispositivos, AS, CPU, grafo e backing, o encerramento da
fibra/I/O e a liberação terminal de callbacks/RCU, código e contextos TCG.
Foram **10.306 verificações** por caso preparado e **10.356** por caso novo.
São verificações do fixture, não essa quantidade de instruções executadas.

Dois controles em cópias isoladas, cada um nos dois relógios, detectam a omissão
do fechamento e a omissão do trabalho da CPU. O segundo controle falha na
verificação do trabalho, antes de tentar continuar com estado de memória antigo.
`analyze_arm_slice.py` aprovou os **quatro casos positivos e quatro negativos**,
conferindo **113 entradas** do manifesto positivo pré-build, as cópias dos
controles e os respectivos arquivos congelados. As fontes nativas compostas continuam nos snapshots locais; a
evidência compartilhada contém seus hashes, os relatórios e os logs.

Os ensaios intermediários, os avisos de formato/protótipo corrigidos e a falha
de seleção do primeiro controle no script foram preservados. Essa última
ocorreu antes da compilação, não é um resultado funcional do backend. Os
artefatos são `2026-12-21-arm-core-slice-{campaign,evidence-index}.json` e o ZIP
da campanha. Os cinco hashes preservados e as contagens de licença continuam
iguais; não houve promoção de executáveis ou bibliotecas de produção.

**Objetivo integral ainda aberto:** a tabela pública continua sem `tcg-arm`.
A transação é uma dependência do seu `run()`, não a fábrica pública completa.
Ainda faltam create/destroy, rollback/recriação, política de serviços, composição
do relógio/eventos e avanço ocioso por essa interface, além dos demais requisitos
das etapas 0–11, taxas sustentadas, periféricos e auditoria de licenças.

### 21/12/2026 — instância ARM com encerramento coordenado entre dona e host

`arm_instance.c/.h` reúne grafo, perfil copiado do descritor, callbacks, IO,
runner, mapa e recibo de retirada num objeto com fases explícitas. A criação
prepara um core novo e só depois tenta realizá-lo. Recusas de preflight deixam
o objeto FRESH, descartável; uma realização nativa parcialmente falha fica
FAILED e continua possuída. O novo observador do core distingue esses casos.
O teste de runtime ocupado confirma que uma recusa anterior à realização não
é confundida com um grafo parcialmente realizado. **O rollback de FAILED ainda
não está implementado**, e esta interface continua privada.

Depois de anexar o executor, a instância publica o gate e oferece mapeamento,
execução em transação completa, reset, contador e request_exit. O blob do
descritor pode ser destruído depois da criação: os metadados necessários foram
copiados. Os buffers mapeados continuam pertencendo ao chamador.

O encerramento começa na dona sob BQL: fecha admissão, espera pedidos já
admitidos, retira os mapas com recibo, aplica os commits pendentes da CPU,
desativa dispositivos e inicia a retirada dos espaços de endereços. Não volta
a READY depois de começar a fechar. Após a saída permanente da fibra, o host
avança a retirada/liberação da CPU, espera os callbacks dos mapas e descarta
grafo e instância. EAGAIN indica trabalho pendente; EBUSY pode indicar referências
externas. O chamador solta a BQL entre tentativas e exclui todos os usuários do
handle antes da liberação final. O runtime global e os buffers são encerrados
separadamente; não se promete que apenas liberar a CPU autorize descarregar a DLL.

**Aceite real limitado, nos dois relógios:** descritor v3 destruído antes de
realizar a CPU, modelo a 16 MHz/96 IRQs/4 bits, flash/RAM/MMIO mapeados pela
instância, timer próprio, IRQ, WFI, reset e **15 instruções guest**. Os quatro
timestamps relativos MMIO permaneceram **250, 312, 812 e 875 ns**. Uma thread
externa pediu saída; o orçamento zero seguinte retornou EXIT sem instruções.
Foram recusados **10.000 pedidos tardios** após fechar e **1.000 após observar
a liberação da CPU**, com o armazenamento da instância ainda vivo.

Uma FlatView mantida pelo teste impediu concluir a reclamação dos mapas e
manteve instância/buffers vivos mesmo depois de liberar a CPU. Após soltar essa
referência, um pin explícito no core impediu o descarte do grafo. Só após liberar
ambos e completar os recibos foram observados os frees do core e da instância;
os dois buffers foram conferidos e liberados depois. Também passaram o
encerramento da fibra/I/O, callbacks RCU e liberação terminal de código/contextos.

Os dois controles, cada um nos dois relógios, detectam a omissão do recibo de
mapas e uma fase que anuncia CPU liberada sem observar seu free. As **quatro
regressões** preparado/transação, nos dois relógios, passaram novamente com
os mesmos dados: 10.306 verificações no preparado e 10.356 no transacional.
O novo fixture teve 11.329/11.337 verificações; a quantidade varia com os polls
dos recibos e não representa instruções adicionais.

`analyze_arm_instance.py` aprovou **duas execuções de instância, quatro controles
negativos e quatro regressões**, conferindo **116 entradas pré-build** do caso
positivo e os snapshots correspondentes. A primeira falha de compilação, por
falta da declaração do recibo de saída da dona, foi corrigida e preservada.
A evidência compartilhada é `2026-12-21-arm-core-instance-{campaign,evidence-index}.json`
e o ZIP da campanha; fontes nativas congeladas permanecem nos snapshots locais.
Os cinco hashes preservados e as contagens de licença continuam iguais.

Esta é a composição do caminho de sucesso que a fábrica precisará conduzir,
**não o registro público completo de `tcg-arm`**. Ainda faltam rollback de
realização parcial, recriação, bridge do runtime e os demais métodos/políticas
da API pública, relógio/eventos/idle, integração definitiva e os demais itens
das etapas 0–11. Não houve promoção de binários, novo MCU de produção ou aceite
de taxa sustentada nesta campanha.
### Rollback ARM antes da criação da CPU — 21/12/2026

`lq_tcg_arm_instance_rollback_empty` permite retirar uma realização falha
somente quando nenhuma CPU foi criada. A reserva do runtime permanece ocupada
até liberar efetivamente o grafo e a instância. Pins externos retornam ocupado;
referências do barramento retiradas via RCU exigem nova tentativa fora da BQL.
Não se força a liberação de objetos ainda referenciados.

O fixture injeta duas falhas: antes de realizar o ARMv7M e na procura nativa
de um tipo de CPU inexistente, após conectar a memória da placa. Em ambos,
verifica ausência de CPU, mantém um pin, recusa outra realização enquanto a
reserva está viva e observa os frees reais. Depois das duas retiradas, cria
uma instância com o mesmo nome no mesmo runtime, executa 15 instruções,
confere quatro acessos MMIO, IRQ/reset e encerra CPU, mapas, grafo e runtime.

O analisador `analyze_arm_empty_rollback.py` aprovou duas execuções positivas,
seis controles negativos e quatro regressões nos relógios legacy/rational.
Conferiu 117 fontes congelados antes do build, os bytes dos snapshots,
executáveis e mapas de link. A primeira falha, causada por uma referência do
barramento ainda aguardando RCU, foi preservada com os demais logs.
Evidências: `2026-12-21-arm-core-empty-rollback-{campaign,evidence-index}.json`
e o ZIP correspondente em `engine/integration/qemu-static/results`.

Este avanço cobre apenas falhas anteriores à criação da CPU. Continuam
pendentes falhas com CPU parcialmente criada, recriação após uso da CPU,
encerramento global sem jamais criar CPU, bridge/fábrica pública `tcg-arm`,
relógios/eventos/idle e os demais requisitos das etapas 0–11. Não houve
promoção de binários nem alteração das contagens da auditoria de licenças.

### Rollback de CPU alocada, antes de iniciar sua realização — 21/12/2026

`lq_tcg_arm_instance_rollback_unstarted` amplia o caminho anterior para a
CPU que já existe como objeto QOM, mas cuja realização nativa ainda não
começou. O ARMv7M nativo atribui `env.nvic` imediatamente antes de chamar
`qdev_realize` da CPU; a presença desse vínculo exclui este rollback, inclusive
quando a realização da CPU terminou em erro. Essa interpretação depende da
sequência do fonte nativo fixado pelos hashes da campanha.

A retirada exige ausência de CPU na lista global, índice não atribuído,
nenhum address space, trabalho pendente, cache de saltos, entrada VMState ou
armazenamento MPU. Exige também referência exclusiva do pai e verifica os
filhos contra pins externos. Remove o vínculo de memória e o objeto da CPU;
os finalizadores nativos liberam seus recursos de inicialização. Depois segue
o rollback do grafo, mantendo a reserva até o descarte efetivo.

O terceiro ponto de falha do fixture recusa a propriedade `vfp` no ARMv7M,
após criar a CPU e antes de atribuir seu NVIC. O teste mantém um pin na CPU,
confere a recusa e a preservação do objeto, solta o pin e observa seu free
real. Também testa a recusa com o marcador NVIC preenchido, sem executar
uma realização parcial real da CPU. Após retirar os três grafos falhos,
cria uma instância funcional com o mesmo nome no mesmo runtime e executa
os 15 passos do oráculo de instruções/MMIO/IRQ/reset.

`analyze_arm_unstarted_rollback.py` confere os snapshots pré-build, os
executáveis/mapas, a execução nos dois relógios, quatro controles negativos,
quatro regressões e os cinco hashes preservados. Evidências da campanha em
`2026-12-21-arm-core-unstarted-rollback-{campaign,evidence-index}.json` e ZIP.
O primeiro controle de pin foi detectado por retirar o campo da CPU enquanto
o objeto ainda estava referenciado; o recibo esperado foi corrigido para essa
verificação. A execução inicial e seus logs também foram preservados.
O marcador de realização é um teste de guarda; não prova rollback depois de
entrar na realização nativa. Esse caso, a recriação após uso efetivo da CPU,
o encerramento global sem CPU, a fábrica/bridge pública e os demais itens
das etapas 0–11 continuam pendentes. Não é uma conclusão geral do LQEMU.

### CPU registrada com falha antes de AS/vCPU — 21/12/2026

`lq_tcg_arm_instance_rollback_registered` cobre a falha depois de registrar
a CPU TCG e antes de criar address spaces ou a vCPU. O fixture define 256
regiões MPU, configuração recusada pelo próprio realizador ARM após alocar
os timers e registrar CPU/cache/TLB/VMState. Não transforma uma realização
bem-sucedida em erro artificial depois de retornar.

A rotina exige essa fronteira: CPU ainda não realizada, sem vCPU, AS,
trabalho pendente, arrays MPU ou arrays de registradores alocados. Mantém
a proteção dos pins de CPU e filhos. Cancela/libera os cinco timers genéricos
da CPU, usa o encerramento nativo dos registros CPU/VMState e cache/TLB e
retém o objeto até completar um recibo RCU. Só depois retira os vínculos NVIC
e delega a retirada do objeto e do grafo aos passos anteriores. A reserva do
runtime permanece ocupada até liberar o grafo inteiro.

O teste mantém um leitor RCU real que encontrou a CPU na lista e conserva
o endereço do cache. Após retirar os registros, ele confere que CPU e cache
ainda existem e lê ambos antes de soltar a época. O rollback retorna EAGAIN
nesse intervalo. Depois são observados os frees reais da CPU e do cache.
Os cinco timers também têm seus frees observados. Esse encerramento foi
adicionado ao caminho normal da instância privada: o finalizador ARM nativo
não retirava esses cinco timers. O fixture confere os cinco frees novamente
ao encerrar a CPU que executou o programa, antes de liberar o runtime.

A campanha final usa os dois relógios, quatro pontos de falha seguidos de
uma realização funcional com o mesmo nome/runtime e os mesmos 15 passos do
oráculo de instruções/MMIO/IRQ/reset. Os controles omitem, separadamente,
a espera RCU, a retirada dos registros, os timers da CPU falha e os timers
da CPU normal. `analyze_arm_registered_rollback.py` confere duas execuções
positivas, oito controles negativos e quatro regressões, além dos snapshots
pré-build, executáveis/mapas e cinco hashes preservados. Evidências:
`2026-12-21-arm-core-registered-rollback-{campaign,evidence-index}.json` e ZIP.
O primeiro oráculo do leitor supunha zero no primeiro byte do cache; esse
campo pertence ao cabeçalho alterado por `call_rcu`. Foi corrigido para ler
entradas do cache fora do cabeçalho. A falha e seus logs foram preservados.

Ainda faltam falhas com AS/vCPU ou dispositivos parcialmente realizados,
recriação após executar CPU, encerramento global sem CPU, bridge/fábrica
pública `tcg-arm` e os demais requisitos das etapas 0–11. A correção dos
timers pertence ao caminho TCG privado; os binários aceitos de produção e
as contagens da auditoria de licenças permanecem preservados.

### Encerramento terminal após CPU realizada e recusa do NVIC — 21/12/2026

O coordenador agora retém e encerra uma instância cuja CPU já tem AS/vCPU,
mas cujo NVIC falhou antes de completar sua realização. O fixture provoca
uma recusa do realizador nativo por quantidade excessiva de IRQs e confere
a mensagem do erro. A configuração original é restaurada pelo injetor;
a instância continua FAILED, sem publicar READY ou executar código convidado.

O encerramento tem três responsabilidades explícitas. Antes da verificação
de conclusão da máquina, `prepare_failed` destaca os dispositivos não
realizados dos barramentos e do QOM, mantendo referências aos seus objetos.
Preserva memória/AS para a thread proprietária processar os commits. Nessa
thread, `close_failed_owner` cria somente os recursos privados de encerramento,
fecha o gate não publicado, retira o registro de mapas vazio, limpa clocks,
timers e vínculos de memória e aposenta os AS. Depois da saída permanente
da thread, `try_dispose` reutiliza os recibos de AS/CPU/RCU para retirar CPU,
grafo e instância. O runtime é encerrado terminalmente; não se libera sua
reserva para recriar uma CPU depois de usar esta vCPU.

O teste começou com a CPU acordada. Isso revelou que os casos anteriores
devolviam o controle ao host por terminarem em WFI. O encerramento normal e
o de falha agora pedem explicitamente a parada da CPU, impedindo que o laço
nativo tente executá-la após retirar seus AS. O fixture confere o contador
nativo de instruções em zero e nenhum callback MMIO do host, os cinco frees
de timers, 10.000 recusas de pedido tardio e mais 1.000 depois de liberar a
CPU. Um pin no core mantém o grafo/instância vivos até a liberação explícita.
Também passa o encerramento dos contextos sem pool de tradução alocado.

A campanha de `analyze_arm_failed_owner.py` cobre duas execuções completas,
oito controles negativos e seis regressões nos dois relógios. Os controles
mantêm indevidamente memória, callback de clock, raízes de dispositivos ou
AS. As regressões repetem os quatro rollbacks anteriores com leitor RCU e
realização funcional, além de preparado/transação e seu oráculo MMIO. O
analisador confere os 118 arquivos dos snapshots pré-build e os cinco hashes
preservados.
Evidências: `2026-12-21-arm-core-failed-owner-{campaign,evidence-index}.json`
e ZIP, incluindo as tentativas que detectaram a exigência do bootstrap,
a falta de parada da CPU acordada e a suposição de pool sempre alocado.

Este caminho cobre a CPU realizada e o NVIC ainda não realizado. Continuam
pendentes falhas posteriores com NVIC/SysTick/DWT parcialmente realizados,
recriação após uso da CPU, encerramento global sem CPU, bridge/fábrica pública
e os demais requisitos das etapas 0–11. Não houve promoção dos binários
aceitos nem mudança das contagens da auditoria de licenças.

### Dispositivos M4 parcialmente realizados e seis sobreposições — 21/12/2026

`prepare_failed` passou a reconhecer os dispositivos realmente inicializados
e as regiões pertencentes ao core M4. Retém SysTick, NVIC, sistema e DWT
quando este já existe; retira os registros VMState/reset/barramento dos
dispositivos realizados ao destacá-los. A memória permanece mapeada até
o proprietário fechar callbacks, timers e IRQs e retirar, numa transação,
as regiões registradas. Regiões desconhecidas continuam recusadas, sem
descartar o grafo. O DWT inicializado também participa do descarte final.

A matriz usa o mesmo executável congelado para seis fronteiras, nos dois
relógios: recusa nativa do NVIC; recusa antes do SysTick; erro injetado dentro
do realizador SysTick após alocar seu ptimer; recusa antes do DWT; erro no
realizador DWT após sua inicialização; erro no realizador do sistema após
todos os filhos completarem a realização. Os últimos cinco são injeções de
falha do fixture, não novas recusas naturais do dispositivo. As regiões
encontradas em cada ponto são, respectivamente, **1, 3, 3, 4, 4 e 6**.
O último caso também exige aceitar os bitbands que o próprio realizador
nativo já destacou/finalizou, sem tentar usar ou liberar esses objetos outra vez.

Quando o ptimer existe, o teste o arma antes da preparação, observa seu free
real e exige ausência do ponteiro após fechar o proprietário. Também exige
fechar o callback do DWT quando existente e esvaziar toda a lista física de
sub-regiões, além do contador nativo de instruções zero e dos recibos de
CPU/AS/contextos. Os controles negativos deixam, separadamente, memória,
clocks, raízes, AS, ptimer, clock DWT ou apenas a região DEMCR mapeada.

`analyze_arm_partial_devices.py` confere **12 casos positivos, 14 controles
negativos e seis regressões**, os snapshots pré-build, executáveis/mapas e
cinco hashes preservados. A primeira matriz positiva não foi recompilada:
seus arquivos de entrada e executável foram preservados e conferidos novamente.
Os controles usam cópias modificadas isoladas e snapshots próprios. Evidências:
`2026-12-21-arm-core-partial-devices-{campaign,evidence-index}.json` e ZIP.

Isto amplia o encerramento terminal do core M4 privado, sem concluir o
LQEMU. Permanecem pendentes outras formas de falha da própria CPU, outros
modelos/dispositivos, recriação após uso, encerramento global sem CPU,
bridge/fábrica pública e os demais requisitos das etapas 0–11. Os binários
aceitos e as contagens da auditoria de licenças não foram promovidos/alterados.

### Erro do handler CPU após AS/vCPU, antes de qdev realizado — 21/12/2026

O encerramento terminal reconhece agora uma CPU M4 que já criou AS/vCPU,
cache, dois registros VMState e os 96 bytes de MPU esperados, mas cujo
handler retornou erro antes de qdev marcar o dispositivo como realizado.
A validação exige também raiz de memória, NVIC e lista CPU consistentes.
Não considera o indicador `created` suficiente para liberar recursos.

O fixture acrescenta a fronteira 11: chama o realizador CPU nativo completo
e injeta um erro no retorno de seu handler, antes da conclusão de qdev.
Isso é uma injeção de falha, não uma nova recusa natural do Cortex-M4.
Um AS temporariamente declarado incompleto deve ser recusado antes de
destacar qualquer dispositivo; depois de restaurar o metadado, o caminho
normal de preparação/owner/AS/saída permanente continua, sem instruções.

Para essa CPU, `qdev_unrealize` seria inócuo por ela não estar realizada.
Depois da saída do proprietário e dos recibos AS, a retirada chama a rotina
nativa de registros CPU/TCG diretamente. CPUs normalmente realizadas mantêm
o caminho de `qdev_unrealize`. Ambos exigem o estado de realização esperado
e aguardam RCU antes de liberar o objeto.

O teste mantém um pin na CPU durante a retirada, observa o free real do
cache, a lista CPU e os registros VMState vazios, enquanto o objeto e seus
96 bytes MPU permanecem vivos. Só então solta o pin e observa a liberação
da CPU, seguida de grafo/instância/contextos. O contador nativo permanece
zero; os pedidos tardios continuam recusados antes e depois do free.

`analyze_arm_cpu_handler.py` confere **14 positivos, seis controles negativos
e seis regressões**, snapshots pré-build, executáveis/mapas e cinco hashes
preservados. Os controles retiram a validação AS ou a desativação dos registros;
também foi reexecutado o controle anterior de CPU registrada antes de AS,
cuja âncora foi ajustada para distinguir as duas chamadas de retirada.
Evidências: `2026-12-21-arm-core-cpu-handler-{campaign,evidence-index}.json`
e ZIP. Outros estados incompletos de CPU continuam recusados; não houve
promoção de binários nem alteração das contagens da auditoria de licenças.
A fábrica/bridge pública, recriação, encerramento global sem CPU e os demais
requisitos das etapas 0–11 permanecem abertos.

### Encerramento sem proprietário de CPU — 21/12/2026

`runtime_empty.inc`, composto sobre o RR nativo fixado pelo inventário,
adiciona uma preparação/conclusão de I/O para o caso sem CPU pendente ou
fibra jamais iniciada. Não fabrica uma saída de thread: o próprio protocolo
nativo já considera uma fibra nunca iniciada quiescente. A nova sequência
retira I/O na thread que a iniciou e só então publica sua conclusão, sem
troca para uma fibra inexistente. Depois usa o encerramento RCU/TCG comum.

Um contador acompanha os grafos próprios até sua finalização, incluindo
objetos frescos e falhos. Tanto a preparação sem proprietário quanto o
encerramento global recusam grafos vivos. Ao começar a retirada terminal,
construção e realização de novos cores são bloqueadas; o caminho sem CPU
não depende da reserva histórica de uma CPU para impedir reutilização.

A matriz cobre os dois relógios sem criar CPU e após repetir os quatro
rollbacks anteriores, que retiram objetos CPU antes de criar AS/vCPU. Nos
dois casos não há argumento/proprietário de vCPU. Ela executa `qemu_cleanup`,
recusa conclusão por outra thread, recusa o join com leitor RCU estrangeiro,
observa um único join, 128 callbacks recursivos, código executável liberado
via VirtualQuery e retirada dos contextos com zero contextos de execução.
Também confere repetição idempotente do encerramento e recusa de novo core.

Os controles negativos permitem grafo vivo, conclusão por outra thread ou
entrada pelo caminho vazio após uma fibra já ter iniciado. Este último é
testado depois de liberar CPU e grafos: ausência atual de CPU não basta.
O objeto RR recompilado usa seu comando original de compilação e substitui
somente o objeto correspondente; fontes/includes e glue têm snapshot próprio.

`analyze_arm_empty_runtime.py` confere **seis positivos, seis negativos e
20 regressões**: matriz vazia e recusa de histórico de proprietário, controles,
sete fronteiras de falha CPU/dispositivos, quatro rollbacks com realização
funcional e preparado/transação. Confere snapshots pré-build, executáveis,
mapas e cinco hashes preservados. Evidências:
`2026-12-21-arm-core-empty-runtime-{campaign,evidence-index}.json` e ZIP.

Esta retirada é terminal e não autoriza descarregar a DLL: ainda não prova
liberação de todas as raízes QEMU/GLib. Recriação, fábrica/bridge pública e
os demais requisitos das etapas 0–11 continuam abertos. Não houve promoção
de binários nem alteração das contagens da auditoria de licenças.

### Ponte privada com I/O próprio e chamadas da thread proprietária — 21/12/2026

`arm_runtime.c/.h` passa a possuir a inicialização nativa usada pela instância
ARM privada. A criação valida e copia o descritor v3 e os callbacks MMIO sem
inicializar QEMU. O início vincula a thread chamadora como proprietária da
CPU, cria uma thread de I/O e usa uma máquina própria, sem construir a placa
STM32 antiga. A fibra nativa fica estacionada entre pares de execução; as
chamadas explícitas da proprietária executam as operações da instância.

A ponte recusa chamadas de outra thread e reentrada. `request_exit` admite
chamadas externas por uma porta atômica; o fechamento bloqueia admissões e
aguarda as já aceitas antes de retirar a instância. Todos os usuários do
handle, inclusive pedidos recusados, devem terminar antes de seu free.
Callbacks recebem a instância emprestada, não podem destruí-la e devolvem o
controle fora do BQL. Os buffers mapeados continuam pertencendo ao chamador.

O fechamento coordena quiescência, `qemu_cleanup` na thread de I/O, saída
permanente da fibra, recibos AS/CPU/mapas, retirada do grafo e encerramento
RCU/TCG. Recusas e pedidos de repetição preservam o handle; somente sucesso
o apaga. Uma inicialização falha também conserva um handle para fechamento,
tanto antes de criar vCPU quanto depois de criar CPU/dispositivos parciais.
A fibra é alocada antes da inicialização global, permitindo recusar falta de
memória antes de deixar uma vCPU dependente de uma fibra inexistente.

`analyze_arm_runtime_bridge.py` verificou **48 positivos, seis controles
negativos e 24 regressões**, com 130 fontes congeladas na construção normal,
identidade dos executáveis/mapas e os cinco hashes preservados. Os positivos
cobrem Thumb/MMIO/IRQ/reset, fechamento acordado com pin no grafo e os 11
pontos de falha de inicialização, nos dois relógios. Repetem esses casos com
as asserções suprimidas somente na unidade da ponte: as operações essenciais
de negociação, preparação, attach, limpeza e restauração da thread não são
efeitos colaterais de `g_assert`. A referência nativa proíbe `G_DISABLE_ASSERT`;
esse ensaio localizado não altera nem anuncia suporte a essa configuração.

Os controles retiram cópia do descritor, proteção de thread ou proteção de
reentrada e são detectados no ponto esperado. As regressões cobrem sete
fronteiras CPU/dispositivos, encerramento vazio, rollbacks da instância e
execução preparada/transacional. O oráculo dos quatro MMIO mantém os mesmos
ciclos e timestamps. O estado de fibra/thread do chamador é preservado.
Evidências: `2026-12-21-arm-core-runtime-bridge-{campaign,evidence-index}.json`
e ZIP. As observações de desenvolvimento foram mantidas, incluindo a recusa
de compilação inicial e a falha do teste por callbacks MMIO instrumentados
não inicializados na máquina nova; a campanha final usa a correção do teste.

Esta ponte é requisito de infraestrutura para a fábrica pública: a API v1
atual recebe modelo/MMIO, mas não recebe descritor ou configuração do tempo.
`engines.c` continua sem `tcg-arm`; ainda falta adaptar e verificar a tabela
completa, sua configuração e a integração real no Core. Esta mudança não
conclui recriação do runtime, descarregamento da DLL, liberação de todas as
raízes globais, auditoria de licenças nem o aceite completo das etapas 0–11.

### Operações verificadas da instância na ponte proprietária — 21/12/2026

`arm_instance` passa a encaminhar IRQ, registradores GDB, memória de
depuração, breakpoints/watchpoints, invalidação de código e save/load pelas
primitivas reais já desenvolvidas. Cada operação exige a proprietária fora
do BQL, entre fatias e com a instância pronta; adquire e libera o BQL para
a primitiva. Erros continuam explícitos, incluindo registrador inexistente,
valor fora da largura, acesso de depuração a MMIO e restauração incompatível.
Recusas preservam as saídas; um save com buffer curto informa o tamanho
necessário em `-ENOSPC`. Os buffers mapeados não fazem parte do snapshot.

O ensaio compõe o dispatcher GDB comum e o ARM a partir de suas fontes
verificadas contra o inventário aceito, usando os comandos de compilação
originais. Mantém a numeração/lista de registradores nativa e substitui
somente o setter M-system antes não implementado pelo callback próprio
anterior. Não reclassifica essas fontes retidas como reescritas ou excluídas.

O encaminhamento de restauração é separado entre a fila nativa (v2) e o
timer ligado à fila Core (v3). Continuam válidas as precondições de origem,
fase, produtores excluídos e níveis externos; não se restaura a placa ou
fila inteira. A integração da fábrica pública ainda precisa resolver como
receber descritor/configuração de tempo e relatar os erros que a API v1
atual não representa. O registro público `tcg-arm`, a integração final no
Core e os demais requisitos das etapas 0–11 continuam abertos.

`analyze_arm_instance_ops.py` aprovou **quatro positivos, oito controles
negativos e 30 regressões**, verificando 144 fontes congeladas na construção
normal, executáveis/mapas e os cinco hashes preservados. Os positivos rodam
os dois relógios, com e sem as asserções da unidade de runtime. Exercitam
registradores inteiros/FP/PRIMASK, recusas sem alterar saídas, depuração de
RAM/flash sem callbacks MMIO, breakpoint sem instruções, watchpoint antes da
escrita e invalidação de um bloco já aquecido. A execução adicional termina
com 26 instruções totais e os quatro MMIO originais mantêm seus timestamps.

Os snapshots nativo e ligado ao Core restauram o registrador alterado,
preservando raw icount e RAM. O blob inválido é recusado; o formato Core não
é aplicado pelo caminho nativo; nenhum `vmstate_load_state` é chamado. A
ligação Core deste ensaio usa SysTick desativado; a regressão separada de
restauração Core cobre o timer armado. Não é aceite da fila/placa completa.

Os controles omitem a proteção de thread ou encaminhamento de watchpoint,
invalidação e load. Os de watchpoint/invalidação são detectados pela escrita
que prossegue e pelo código antigo em cache, antes das recusas de parâmetros.
As primeiras observações, que detectavam esses controles por validações
anteriores, foram mantidas. As regressões cobrem ponte acordada, 11 falhas
de inicialização, preparado/transação e restauração Core.
Evidências: `2026-12-21-arm-core-instance-ops-{campaign,evidence-index}.json`
e ZIP. Não houve promoção de binários nem mudança nas contagens da auditoria
de licenças; esta entrega não conclui o backend público nem as etapas 0–11.

### API pública v2 e fábrica ARM experimental — 21/12/2026

`cpu_checked.h` acrescenta uma tabela pública separada, `LqCpuEngineChecked`,
obtida por `lq_cpu_engine_checked("tcg-arm", 2)` quando o provedor é ligado
com `LQEMU_WITH_TCG_ARM_CHECKED`. A tabela v1, seu layout e seu lookup não
mudam. O build portátil continua sem registrar TCG; o executável experimental
liga a tabela v2 completa a `arm_engine.c`, sem funções nulas ou CPU sintética.
O perfil atual é Cortex-M4F com runtime nativo exclusivo, sem concorrência
com outra placa nativa, recriação após fechamento ou descarregamento da DLL.

A criação recebe modelo, descritor v3 e callbacks, copia o que precisa e
só publica o handle no sucesso. O início separado vincula a proprietária;
uma falha conserva um handle fechável. O fechamento pode retornar repetição
ou recusa conservando o handle e os buffers. Todas as operações retornam
status. Um serviço nativo desconhecido retorna `LQ_CPU_RUN_SERVICE`, com
contabilidade e diagnóstico preservados, sem motivo público de parada.
`time_status` relata uma falha de conclusão temporal posterior à execução;
o chamador deve parar o agendamento antes de continuar nesse caso.

O provedor mantém suspenso o warp automático durante sua vida de execução.
Publica tempo já concluído e despacha timers virtuais nativos entre fatias.
`idle` limita o avanço pelo orçamento do chamador e pelo primeiro timer;
atualiza ciclos decorridos sem cobrar instruções. O rearme deixa um sinal
interno de saída de TB após WFI: sem trabalho arquitetural ele não impede o
avanço ocioso. Um pedido explícito do host continua impedindo esse avanço,
via gate próprio. Não há supressão geral de pedidos de saída da CPU.

O limite ocioso do chamador usa a fronteira exata dos ciclos, incluindo fase.
Usar seu teto em ps poderia exigir outro ciclo. Sem evento nativo, a fração
final é publicada antes do retorno; com evento, o callback ocorre no prazo
nativo e a CPU mantém a primeira fronteira que o alcança. A validação inclui
168 MHz racional, cuja fase não aparece nos casos inteiros de 16 MHz. O modo
legado só aceita períodos/instantes representáveis exatamente nessa operação;
outras combinações retornam erro explícito, sem arredondamento silencioso.

A API v2 não define o fator 1x/1,5x/2x/2,5x/3x/Livre: esse ritmo continua
pertencendo ao Scheduler do sistema inteiro. O chamador limita run/idle pelos
prazos de todos os dispositivos externos. A fila usada por este perfil é a
nativa; ainda faltam ligar o provedor ao Core e à fila própria, construir e
validar o artefato de biblioteca consumido pelo Core e concluir as licenças,
as demais arquiteturas e o aceite integral das etapas 0–11. Não houve promoção
de binários nem mudança nas contagens da auditoria de licenças.

`analyze_arm_public_engine.py` aprovou **27 positivos, 14 controles negativos,
oito regressões e um teste portátil v1**: 50 cenários no total. Conferiu 149
fontes congeladas na construção normal, executáveis/mapas e cinco hashes
preservados. Os positivos incluem os dois relógios de 16 MHz, 168 MHz
racional, unidade de runtime com asserções suprimidas e 11 falhas de início
nos dois relógios. O teste MSVC portátil mantém a conformidade v1 e confirma
a ausência do provedor TCG quando seu flag de ligação não está habilitado.

O cliente v2 usa todas as operações da tabela, programa NVIC/SysTick por
instruções reais e termina com 39 instruções. Confere dois MMIO nos ciclos
6/7, reentrada recusada, serviço desconhecido explícito, breakpoint antes de
executar, watchpoint antes da escrita, código alterado após invalidação e
snapshot restaurado sem reverter RAM. Esperas zero, limitadas e por SysTick
não cobram instruções; overflow e pedido explícito de parada preservam as
saídas. Um pin mantém o grafo vivo depois de liberar a CPU, com handle ainda
retido; o fechamento final observa os frees e o join RCU/código retirado.

Os controles quebram versão, serviço, retenção do handle, contabilidade
ociosa, distinção de kick/parada e fronteira/fase fracionária. Regressões
verificam operações da instância, preparado/transação e restauração Core.
As observações anteriores foram preservadas, incluindo a expectativa inicial
de erro de reentrada e o diagnóstico do kick interno que bloqueava idle.
Evidências: `2026-12-21-arm-core-public-engine-{campaign,evidence-index}.json`
e ZIP. São provas do perfil experimental, não de integração ou promoção no
Core, vazão sustentada, aceite de 3x/Livre ou conclusão das etapas 0–11.

### DLL do provedor e cliente MSVC externo — 21/12/2026

`build_checked_arm_library.py` produz `lqemu-cpu-arm.dll` isolada, a partir
dos objetos imutáveis da campanha pública aceita. Retira o objeto do ensaio
e o wrapper DLL legado, restaura o objeto main original e liga os 456 objetos
reutilizados, mais a configuração própria de biblioteca. Não altera o
produtor aceito. A única adaptação de execução TLB é a ponte de mapa própria;
não há wrappers de teste para CPU, free, threads ou VMState no artefato.

A DLL exporta os dois lookups públicos. Também conserva 196 exports
explícitos herdados de Pixman/Slirp/inventário, todos presentes na referência;
não exporta `lqemu_main`. Os exports, resposta de ligação, mapa e hashes dos
objetos ficam registrados. O binário experimental permanece local, sem
promoção dos binários de produção ou reclassificação de licenças.

O primeiro cliente externo revelou que a negociação de stop ainda dependia
das variáveis internas usadas pelo ensaio monolítico. `arm_library_profile.c`
fixa essas portas de ciclo de vida dentro desta DLL: habilita a retirada
coordenada e impede as retiradas automáticas que duplicariam a posse do
provedor. Desabilita os selftests internos nessa configuração. Outros
`getenv`, incluindo a seleção de relógio, continuam usando o UCRT original,
com resolução de função em cache atômico. O ambiente do host não é alterado.
Isso não modifica as políticas do executável de referência ou do Core atual.

`cpu_checked_dll_client.c` é compilado pelo MSVC com somente os cabeçalhos
públicos e Win32/CRT. Não liga objetos, import library ou cabeçalhos QEMU.
Resolve o lookup dinamicamente e exerce todos os métodos: criação com cópia
do descritor, thread estrangeira/exit, MMIO/IRQ, registradores, breakpoint,
watchpoint, invalidação, snapshot, espera limitada e SysTick programado pelo
firmware. Faz 39 instruções, conserva buffers do CRT do host até fechar e
confere os tamanhos ABI 32/40/176 e a restauração da condição de fibra.

`analyze_checked_arm_library.py` verificou **nove casos**: seis execuções
ABI (16 MHz nos dois relógios e 168 MHz racional, com ambiente limpo e flags
internas conflitantes), duas recusas de descritor e uma recusa de DLL ausente.
Confere fontes congeladas, reutilização exata dos 456 objetos, exports,
artefatos e os cinco hashes preservados. Logs observam join RCU, retirada de
código/contextos; o módulo permanece carregado até terminar o processo,
porque liberação de todas as raízes QEMU/GLib ainda não foi provada.

Evidências: `2026-12-21-arm-core-checked-library-{campaign,evidence-index}.json`
e ZIP. Esta entrega cria e testa o artefato de biblioteca através da ABI que
o Core MSVC consumirá. A seleção/ligação no Core real, sua fila própria,
múltiplos runtimes/recriação, licenças e aceite completo das etapas 0–11
continuam pendentes.

### Sessão C++ do Core na worker real do Scheduler — 21/12/2026

`core/src/mcu/lqemu/CheckedCpuSession` consome a tabela pública v2 sem
cabeçalhos ou objetos QEMU. O alvo `lqemu_checked_host` integra a sessão ao
projeto do Core; o executável de produção preservado não foi recompilado.
A construção copia caminho, modelo, descritor e callbacks. `start()` carrega
a DLL, cria a CPU e inicia o runtime na thread da simulação. As demais
operações exigem essa thread, exceto `requestExit()`. A publicação do handle
usa o mesmo mutex da solicitação de saída, inclusive durante o bootstrap.

O primeiro ensaio expôs uma diferença importante em relação ao cliente C:
carregar a DLL na thread principal e iniciar na worker deixava o leitor RCU
do carregamento fora do encerramento. Os 14 casos falharam no fechamento e
foram preservados. Transferir carregamento/criação para `start()` na worker
resolveu os 14 casos seguintes. A revisão final também exerce solicitações
concorrentes de saída antes/durante a inicialização: outros **14 casos passaram**.
Uma DLL previamente carregada por outra thread continua fora deste perfil;
não se tenta remover leitores RCU de terceiros.

A sessão retém os buffers compartilhados até o fechamento confirmado; o
chamador não pode redimensioná-los enquanto mapeados. Callbacks capturam
exceções C++, pedem retorno da CPU e permitem recuperar a exceção após
contabilizar a execução. Falha de limpeza preserva recursos em quarentena;
o caminho normal fecha explicitamente na worker antes de pará-la. A DLL
permanece carregada durante a vida do processo.

`checked_cpu_scheduler_test` usa a worker e a fila reais do Scheduler, com
um firmware Cortex-M4F de 16 MHz. Confere escrita publicada em **438 ns**,
entrada externa em **450 ns**, leitura publicada em **500 ns** e IRQ em
**750 ns**. Os grants da fixture respeitam o próximo prazo de entrada;
12 instruções e três ciclos ociosos totalizam 15 ciclos. A escrita não fica
visível antes de seu evento. Os buffers sobrevivem à liberação das cópias
do chamador e são retirados depois do fechamento. Thread estrangeira é
recusada sem modificar saídas, mas pode solicitar exit. Um callback que
lança exceção termina com sete instruções contabilizadas e fechamento válido.

A matriz final cobre 1,00x/1,50x/2,00x/2,50x/3,00x/Livre nos dois relógios,
mais exceção de callback em cada relógio: **14 casos**. Todos preservam os
mesmos dados e timestamps virtuais. É uma prova curta de ordenação e posse,
não uma medição sustentada de taxa. O requisito global continua valendo para
MCU, FPGA, CLP e demais participantes: acelerar o tempo de parede sem mudar
os instantes virtuais ou perder amostras dos gráficos.

`test_checked_arm_scheduler.py` congela os fontes antes de compilar/executar;
`analyze_checked_arm_scheduler.py` confere ZIPs, hashes, logs, projeto MSVC,
ligações dos alvos e os cinco artefatos preservados. Evidência:
`2026-12-21-arm-core-scheduler-campaign.json` e `-evidence.zip`, incluindo as
42 observações. Não distribui a DLL nem fontes nativos QEMU. Seleção pelo
`McuComponent`, cálculo geral de grants, substituição da fila nativa de
timers, recriação/descarregamento, demais arquiteturas, licenças e aceite
completo das etapas 0–11 continuam pendentes.

### Grants automáticos e transações MMIO na fila do Core — 21/12/2026

`CheckedCpuScheduler` substitui as fatias fixadas pela fixture por limites
calculados com o relógio racional próprio (`engine/core/src/time.c`) e o
próximo evento não Quiet do Scheduler. Obtém a frequência física inicial do
descritor validado, sem multiplicá-la pela velocidade de reprodução. O alvo
do Core liga os leitores próprios de descritor e relógio, sem incluir QEMU.

Um grant de execução termina estritamente antes da próxima entrada; assim,
uma leitura que termine exatamente no instante da entrada espera essa
entrada. Na falta de um ciclo inteiro disponível, o driver agenda seu
despertar no prazo em vez de inventar ciclos. Eventos Quiet da própria CPU
não limitam o grant. Todos os eventos de entrada no instante atual são
drenados antes de continuar, inclusive os criados por outro callback nesse
mesmo instante. O máximo de ciclos por chamada limita a duração de cada
retorno ao Core. Idle contabiliza apenas ciclos ociosos e respeita o prazo
externo e os timers nativos; uma recusa de idle recalcula o limite de run.

MMIO solicita retorno depois da instrução. A escrita é uma transação na fila
do Core no teto em ns de sua fronteira racional. A leitura separa amostragem
sem efeitos visíveis e commit opcional no mesmo instante calculado; isso
permite read-to-clear/FIFO sem publicar seus efeitos antes da hora. O driver
contabiliza os ciclos/instruções realmente devolvidos e confere o contador
nativo. Breakpoint/parada/falha de callback são entregues após alcançar a
fronteira já contabilizada e os commits pendentes. Cancelamento por outra
thread usa o gate de exit; fechamento continua na worker e é repetível.

O firmware do novo teste habilita IRQ0 com três instruções reais antes de
entrar no programa. Não há grants ou avanços ociosos fixados pela fixture.
A escrita em 438 ns cria dinamicamente a entrada em 450 ns; a leitura é
publicada em 500 ns, a IRQ em 750 ns e o breakpoint em 938 ns, com 12
instruções e 15 ciclos totais. Um observador Quiet anterior à escrita não
vê seu efeito. Uma variante coloca a entrada exatamente em 500 ns, outra
limita cada grant a um ciclo. A IRQ é criada por um callback no instante
em que outro despertar da CPU já estava na fila.

Passaram **42 casos positivos**: 28 do driver automático e 14 regressões da
sessão. Cobrem os dois relógios a 16 MHz, taxas 1/1,5/2/2,5/3/Livre, leitura
na fronteira, grants de um ciclo, cancelamento e exceções de amostragem/commit.
Quatro casos racionais a 168 MHz preservam a fase: escrita/entrada/leitura/IRQ
em 42/43/48/72 ns e conclusão em 90 ns, também com 12 instruções/15 ciclos.
Três controles negativos isolados foram detectados: permitir igualdade no
grant de run, publicar escrita imediatamente e ignorar entrada pendente no
instante atual. Nenhum controle altera o repositório ou a DLL aceita.

`test_checked_arm_driver.py` congela os fontes/descritores antes do build;
`analyze_checked_arm_driver.py` confere a matriz, traces, mutações exatas,
artefatos MSVC, ZIPs e os cinco hashes preservados. Evidências:
`2026-12-21-arm-core-driver-campaign.json` e `-evidence.zip`, com 88 observações
incluindo smoke e campanha intermediária. A DLL continua local e inalterada.

O perfil ainda é de placa discreta com frequência fixa: produtores de
entrada precisam ser serializados na worker, e eventos Quiet não podem
alcançar entradas da CPU. Não está ligado à seleção padrão do `McuComponent`
nem ao horizonte de integração contínua do solver. RCC/rebase durante a
execução, fila própria substituindo os timers nativos, demais arquiteturas,
recriação/descarregamento, licenças e aceite sustentado de taxa continuam
abertos. Esta campanha não conclui as etapas 0–11.

### Integração com passos aceitos do solver e entradas contínuas — 21/12/2026

`Scheduler::makeSettledTimer()` conserva o despertar na fila até o passo
transiente ser aceito, convergir e publicar o estado estável/sensores. Os
eventos ordinários do mesmo instante são processados antes; os timers desse
tipo conservam sua ordem entre si. Apenas um roda por passagem aceita, fora
do mutex, permitindo assentar o trabalho que ele cria antes do próximo.
Pausa mantém o timer pendente; reset o retira. Os timers comuns conservam
seu caminho anterior. Testes cobrem rollback, publicação, entrada atrás do
timer, FIFO, novo trabalho no mesmo instante, pausa/resume e reset.

`CheckedCpuScheduler::Inputs::Continuous` usa esse timer e limita execução
e idle à fronteira que o Core já aceitou. A CPU avança uma instrução/ciclo
por vez nesse perfil; a leitura não pode observar uma fronteira ainda não
publicada. O modo discreto conserva os grants em blocos. Esta integração
une a posse da CPU, o relógio e as transações MMIO à aceitação do solver,
sem multiplicar a frequência física pelas taxas de reprodução.

O teste usa `Capacitor`, `ComponentMatrixView` e `CircuitGroup` reais do Core
para resolver RC de 1 kohm/100 pF com fonte de 1 V e condição inicial zero.
Força uma rejeição adaptativa e executa firmware real que lê o sensor por
MMIO e escreve o resultado de volta. Em 16 MHz, lê em 125 ns e publica em
188 ns; em 168 MHz racional, 12/18 ns. São três instruções/três ciclos e
fechamento na worker. O analisador recompõe os passos aceitos com frações
exatas, independentemente do solve C++: amostras 677369 e 110931, na escala
de um milhão. Todas as taxas conservam amostras e instantes.

Passaram **57 casos**: 14 contínuos, 28 regressões do driver discreto,
14 da sessão e a suíte completa do Scheduler, incluindo os novos contratos.
O build compartilha o objeto do Scheduler entre os três clientes nativos,
reduzindo recompilações. Fontes, descritores e cabeçalhos Eigen foram
congelados antes de compilar; seus ZIPs completos permanecem locais. Logs,
inventários e verificação racional estão em
`2026-12-21-arm-core-continuous-{campaign.json,evidence.zip}`. Os cinco hashes
protegidos e a DLL aceita permanecem iguais; não houve promoção de binários.

Este é o caminho real dos componentes/matriz e callbacks transientes do
Scheduler, ainda sem selecionar o provedor pelo `McuComponent` da sessão
completa. O modo contínuo prioriza correção sem lookahead; vazão sustentada
e antecipação baseada em garantias de estabilidade ainda precisam de aceite.
Paradas de debug são detectadas quando ocorre a próxima chamada checked,
não há nova promessa de precisão temporal de debug neste perfil. Continuam
abertos o carregamento/parada pelo Core completo, RCC/rebase, fila própria
substituindo timers nativos, demais arquiteturas, recriação/descarregamento
e licenças. As etapas 0–11 seguem em andamento.

### Sessão completa: backend direto no McuComponent — 21/12/2026

O caminho agora chega ao `SimulationSession` e ao `McuComponent` reais.
`loadCheckedMcuFirmware(index, image)` seleciona explicitamente a biblioteca
para uma imagem já carregada (`CheckedFirmware`: DLL/modelo/descritor e mapas
de memória com backing compartilhado). Não cria arena nem processo QEMU.
Os módulos/pinos continuam vindo do `IMcuAdapter`; MMIO vai aos mesmos
`QemuModule` usados pelo componente, e suas saídas chegam à matriz elétrica.
O carregamento legado continua como padrão e a troca/recriação deste runtime
terminal é recusada explicitamente.

`Scheduler::submitOwnerTask()` permite iniciar na worker fora do mutex do
Core, mesmo pausada ou aguardando consumidores, sem avançar tempo virtual.
Futuros propagam exceções; a parada cancela tarefas pendentes. Isso evita
carregar a DLL na thread de UI e evita tentar tomar o mutex do Scheduler
dentro de um comando que já o segura. Os testes verificam thread, pausa,
mutex liberado, exceção e promessa cancelada na parada.

A sessão exige uma worker existente e o chamador externo usa a API de carga;
callbacks da worker podem usar o método do componente fora do mutex.
O backend usa entradas contínuas aceitas. Leituras legadas com FIFO ou
read-to-clear acontecem no instante aceito, sem lookahead, e publicam pinos
e wakeups pelo commit. Uma IRQ solicitada durante a leitura fica retida até
o retorno da DLL, antes de atualizar pinos que poderiam criar IRQs mais novas.
`setCheckedIrq()` recusa thread estrangeira. A posição da CPU é publicada
atomicamente para `clockNs()`, inclusive quando não há acessos a periféricos.

`stopMcuFirmware()` e `stopSimulation()` fecham o runtime pela worker. Abort
invalida callbacks pendentes sem adquirir o mutex do Scheduler; o fechamento
pode ocorrer dentro da fila de comandos. Tokens fracos impedem que commits
ou timers antigos acessem um driver encerrado. Os buffers ficam retidos até
a retirada nativa terminar. Falhas de operação aparecem no log e em
`PluginHealthStatus::Faulted`; acessos de módulo diferentes de 32 bits são
recusados, sem inventar valores ou uma escrita parcial.

`checked_mcu_session_test` usa sessão, fábrica de componentes, módulos,
fonte de 3,3 V, resistor, terra e solver reais. Firmware ARM escreve GPIO,
lê a entrada do circuito e ecoa o valor. Em 16 MHz, os três acessos ocorrem
em 188/250/313 ns; a 168 MHz racional, 18/24/30 ns. Verifica pinos acima de
3 V, retorno 1, IRQ durante leitura, relógio publicado, ausência de arena,
recusa de recarga, fechamento pausado sob o mutex de comandos, liberação dos
buffers e ausência de callbacks depois de parar. A remoção respeita a regra
da sessão: primeiro parar completamente, depois remover o componente.

Passaram **76 casos**: 18 da sessão completa (taxas 1/1,5/2/2,5/3/Livre,
dois relógios, 168 MHz racional, origem de 1000 ns e largura não suportada),
14 contínuos, 28 do driver, 14 da sessão CPU e as suítes Scheduler/MCU legado.
O primeiro ensaio usava remoção com a sessão apenas pausada; a recusa e os
logs ficaram preservados antes de corrigir a sequência do teste. O pacote
`2026-12-21-arm-core-mcu-session-{campaign.json,evidence.zip}` registra 229
casos das campanhas e o diagnóstico antecipado. A auditoria verifica fontes,
objetos/artefatos, traces e cinco hashes preservados; 97 objetos compilados
permaneceram idênticos no último build. A DLL aceita e o Core de produção
continuam iguais, sem redistribuição de binários ou fontes nativos QEMU.

Esta entrega une CPU, memória, MMIO/IRQ, pinos, solver, controle e retirada
pelo Core completo. O acesso ainda é pela API C++ de imagem: frontend/IPC e
decodificador ELF/bin não foram ligados. Não aceita automaticamente uma placa
STM32 completa nem traduz os registradores de IRQ dos adaptadores legados.
Continuam pendentes RCC/rebase, fila própria substituindo timers nativos,
demais arquiteturas/periféricos, recriação/descarregamento, licenças e aceite
de vazão sustentada. O modo contínuo ainda avança um ciclo por fronteira;
as etapas 0–11 não estão concluídas.

### Integração de arquivos, IPC e CoreClient — 21/12/2026

O caminho de carga agora aceita arquivos reais: `loadCheckedMcuFirmwareFile()`
no Core, `loadMcuFirmware` com `backend: "lqemu"` no IPC e
`CoreClient.loadCheckedMcuFirmware()` na extensão. A chamada informa biblioteca
CPU, descritor compilado do chip e firmware; recebe a identidade da execução,
instância e geração como strings, preservando inteiros maiores que 2^53.
É necessário manter a worker ativa; ela pode estar pausada durante a carga.
O backend legado continua sendo o padrão. Ainda falta ligar a seleção à UI
e declarar compatibilidade dos adaptadores/placas completos.

O loader próprio aceita bin e ELF32 ARM little-endian estático, com orçamento
de arquivo/memória, verificação de segmentos, permissões, sobreposição e
vetores Cortex-M. Bin usa a flash única ou `rawBase` explícito. ELF respeita
o endereço físico de carga: `.data` com LMA em flash e VMA em RAM permanece
na flash para a cópia pelo startup; RAM começa zerada. Segue os campos de
[program headers ELF](https://gabi.xinuos.com/elf/08-pheader.html) e a distinção
[LMA/VMA do GNU ld](https://sourceware.org/binutils/docs/ld/Output-Section-LMA.html).
Os mapas vêm do descritor e compartilham o armazenamento do alias de boot;
as leases duram até a retirada nativa. Aliases graváveis são recusados até
validar coerência nativa de código. Não suporta relocação, ELF dinâmico/TLS,
HEX/UF2 ou outra CPU. O modelo aceito nesta integração é Cortex-M4F.

A matriz cobre carga fria sem DLL, arquivos bin/ELF na sessão física, carga
pela named pipe real, identidade, GPIO/solver, parada e caminhos Unicode no
Windows. A consulta de tensão dos testes ocorre na worker, fora do mutex,
evitando competir com a telemetria não bloqueante do Core. O primeiro build
falhou por uma macro do helper de teste; uma campanha posterior preserva
uma recusa transitória de telemetria antes de sincronizar a observação.
Esses resultados ficam retidos junto à campanha final, sem apagar falhas.

Passaram **105 casos** na campanha final: 76 regressões anteriores, 16 cargas
de arquivo na sessão, 12 execuções pelo IPC e uma suíte fria com oito imagens
válidas e 33 recusas. Cada execução IPC também verifica seis pedidos inválidos
(72 recusas). Passaram os **15 testes do CoreClient**. O pacote
`2026-12-21-arm-core-firmware-files-{campaign.json,evidence.zip}` verifica fontes
congeladas antes dos builds, executáveis, logs, objetos reutilizados e os cinco
hashes preservados. Retém ainda o build inicial, o smoke e a campanha com a
recusa transitória. Os arquivos completos de entrada ficam locais; o Git recebe
metadados/logs, sem redistribuir a DLL nem fontes nativos QEMU.

Esta entrega integra várias frentes, mas não encerra as etapas 0–11.
Continuam pendentes RCC/rebase, fila própria substituindo timers nativos,
demais arquiteturas/periféricos, recriação/descarregamento e fechamento das
licenças. A seleção pela UI, GDB pelo IPC e o aceite de vazão sustentada
também permanecem abertos. As taxas globais 1/1,5/2/2,5/3/Livre continuam
usando tempo virtual: acelerar a execução não altera timestamps dos gráficos
nem a frequência física do chip. A DLL experimental e o Core de produção
preservados não são promovidos por esta campanha.

### GPIO STM32 próprio ligado ao circuito — 21/12/2026

O adaptador STM32 legado interpreta os valores efetivos enviados pelo QEMU,
mas depende dele para manter registradores/flags/IRQ e RCC. Selecioná-lo na UI
como se já implementasse o SoC do LQEMU esconderia essa dependência. O próximo
passo foi construir a IP própria, sem copiar a implementação GPL-2.0 do QEMU.

`engine/ip/st_gpio` é C11 independente, baseado no capítulo 8 do
[RM0090 da ST](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf).
Modela MODER, OTYPER, OSPEEDR, PUPDR, IDR, ODR, BSRR, LCKR e AFRL/H;
prioridade de set sobre reset no BSRR; sequência de trava por pino; máscaras
de configuração travada; acessos byte/halfword/word por lane (LCKR exige word);
saída push-pull/open-drain, pulls e leitura digital desabilitada em analógico.
Reset do periférico libera a trava e preserva o nível externo dos pads.
AFRL/H armazenam a seleção; os produtores de função alternativa são outra IP.

`makeCheckedStm32GpioAdapter()` cria módulos e pinos pelo descritor compilado:
IP/versão, bases, tamanhos, parâmetros de reset/porta e pinos do encapsulamento.
Não depende do adaptador legado nem de uma DLL de periféricos. O perfil
explícito é **somente GPIO**, com clock fornecido pelo descritor da CPU:
RCC/gating/rebase, EXTI, NRST e produtores de AF ainda não estão ligados.
Acesso a outro periférico ou fora dos registradores implementados falha;
este perfil não anuncia compatibilidade com firmware STM32 geral e ainda
não é oferecido como placa completa no catálogo/UI.

O teste executa firmware ARM real, carregado de ELF, na sessão/circuito do
Core: PA0 dirige resistor/terra; PA1 recebe 3,3 V; IDR volta à SRAM da CPU.
Três observações verificam alto, baixo e set/reset simultâneos, mantendo
os instantes virtuais independentemente da taxa do hospedeiro. Só os bits
dos dois pinos ligados são comparados no IDR; outros pads conservam os pulls
de reset do descritor. A primeira campanha retém a comparação excessiva do
IDR inteiro antes de corrigir essa expectativa do teste.

Passaram **120 casos**: os 105 anteriores, a suíte da IP com **547 checks**
e 14 execuções do GPIO nativo nas taxas 1/1,5/2/2,5/3/Livre, nos dois modos
de clock a 16 MHz, mais duas a 168 MHz racional. O teste também recusa seis
descritores inválidos e verifica cópia dos metadados, ausência de arena e
liberação das leases. As transições de PA0 são 250/563/688 ns a 16 MHz e
24/54/66 ns a 168 MHz; os bits 0/1 de IDR voltam como 3. O alvo independente
`st_gpio_test` do engine passou no CTest. O pacote
`2026-12-21-arm-core-stm32-gpio-{campaign.json,evidence.zip}` retém a falha
inicial e os resultados finais, com fontes congeladas e hashes verificados.
Foram reutilizados **106 objetos** na campanha final. Os cinco artefatos
preservados e a DLL experimental continuam iguais; não há promoção de binário.

Esta integração avança a etapa 9; ainda falta o teste diferencial contra a
referência e o aceite do STM32 completo. Não encerra as etapas 0–11 nem as
pendências de licenças, ciclo de vida ou desempenho. A IP aceita subwords,
mas a ponte MMIO atual do componente checked continua exigindo 32 bits;
bit-band de periférico também continua pendente.

### GPIO → SYSCFG/EXTI → NVIC no Core — 21/12/2026

`st_exti` implementa o caminho de interrupções dos GPIOs 0–15: seleção de
porta pelos quatro EXTICR do SYSCFG, bordas de subida/descida, IMR, SWIER e
PR com limpeza W1C. A referência de registradores é o capítulo 12 do
[RM0090](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf).
Os sete grupos de IRQ usam nomes e números do descritor; duplicatas,
grupos ausentes, versões desconhecidas e topologia inválida são recusados.
As linhas internas 16–22 e o caminho de evento/WFE ainda não são modelados:
EMR não zero e outros acessos não suportados falham explicitamente.

`makeCheckedStm32ExtiAdapter()` acrescenta os dois módulos ao perfil GPIO,
mantendo os 51 pinos físicos e o relógio fixo fornecido pelo descritor.
Uma capacidade C++ privada (`CheckedIrqSource`) evita alterar a ABI dos
plugins e recompilar todo o Core. O runtime consulta as mudanças antes de
run/idle, fora do mutex do Scheduler e dos callbacks da CPU. Só amostra os
níveis finais aceitos pelo solver; não transforma iterações tentativas em
IRQs. Dirty flags evitam percorrer todos os pads a cada instrução quando
nada mudou. Um grupo permanece ativo até limpar o último PR correspondente.

O teste real usa uma fonte de tensão ligada a PB1. Firmware ARM configura
EXTICR, EXTI e NVIC, marca prontidão na SRAM e entra em WFI. Uma subida em
10.000 ns e uma descida em 20.000 ns devem executar dois handlers, com IPSR
23 (IRQ externa 7), ler PR=2, limpá-lo e retornar ao WFI. O teste também
verifica agrupamento, amostragem explícita, ausência de arena e retirada.

A primeira campanha passou a suíte da IP, mas revelou uma falha no leitor
de metadados antes de carregar a DLL: nome e número da IRQ estavam trocados.
O formato correto é `periférico, número, nome`. O leitor foi corrigido e
foram acrescentadas seis recusas de descritores inválidos; logs/código de
saída e hash do dump inicial são retidos, sem redistribuir o dump.

Passaram **135 casos** na campanha final: 120 regressões anteriores, a suíte
EXTI com **3.042 checks** e 14 execuções nativas nas taxas 1/1,5/2/2,5/3/Livre,
com os dois modos de clock a 16 MHz e mais dois casos a 168 MHz racional.
Os dois alvos independentes do engine (`st_gpio_test` e `st_exti_test`)
passaram no CTest. O pacote
`2026-12-21-arm-core-stm32-exti-{campaign.json,evidence.zip}` verifica fontes
congeladas, artefatos, firmware compilado, logs e os cinco hashes preservados.
Retém também os dois casos iniciais, incluindo a falha do leitor. Na campanha
final foram reutilizados **105 objetos**, com o conjunto comum do Core intacto.
A DLL experimental e o executável de produção preservados continuam iguais.

Continuam pendentes RCC/gating/rebase, NRST, produtores de função alternativa,
demais periféricos, testes diferenciais e aceite completo do STM32. Esta
integração não aprova evento/WFE, precisão de ciclos de cada instrução,
vazão sustentada ou encerramento global/recriação do backend. As etapas
0–11 continuam em andamento.

### RCC: enables e resets reais no perfil HSI — 21/12/2026

`st_rcc` e `makeCheckedStm32RccAdapter()` acrescentam o RCC aos módulos
GPIO/SYSCFG/EXTI, usando base e versão do descritor. A implementação própria
segue o capítulo 7 do [RM0090](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf).
AHB1ENR/AHB1RSTR controlam os nove GPIOs; APB2ENR/APB2RSTR controlam SYSCFG.
Desligar o clock bloqueia acessos ao registrador, mas mantém a configuração
e a saída física latched. Reset aplica os valores de reset ao GPIO e libera
a trava LCKR; mantê-lo ativo impede escritas. O nível externo dos pads é
preservado. Reset de SYSCFG altera somente o mux, sem apagar IMR/PR do EXTI.

O perfil exige **HSI nominal de 16 MHz**. A API pública checked v2 ainda não
oferece mudança de frequência em execução. Por isso o RCC não anuncia um
PLL/divisor novo enquanto a CPU continuaria no clock antigo: mudanças de
HSE/PLL/divisores são recusadas, com estado preservado. Firmware que tenta
ativá-las recebe falha explícita no componente e o runtime é retirado.
Desabilitar CCM, os demais periféricos e modos de baixo consumo também
continuam pendentes. O suporte atual cobre enables/resets; **não conclui o
RCC nem o rebase de clocks**.

O próximo aceite de clocks precisa de uma operação nativa que altere a razão
temporal da CPU e seu clock de timers internos, seguida pelo mesmo rebase no
driver do Core, na fronteira do acesso RCC já contabilizado. Deve preservar
tempo/ordem, reconciliar SysTick e deadlines existentes, validar snapshots
e testar trocas em WFI e execução. Mudar somente `realTimeRate` não atende:
essa taxa continua sendo o ritmo do hospedeiro, independente da frequência
física do chip.

O teste ARM real habilita GPIOA, dirige PA0, desliga seu clock e tenta escrever
ODR, reabilita, aplica/mantém reset e reprograma a saída. Cinco observações do
circuito verificam retenção, bloqueio e reset nos instantes virtuais corretos;
SRAM verifica as leituras bloqueadas e ODR final. O mesmo teste confere
SYSCFG gated, reset sem apagar PR, IRQ desativada após W1C e recusa de descritor
com clock de reset incompatível. Outro firmware força PLLON e deve encerrar
com health faulted e leases retiradas. A interface RCC fica em header privado
próprio, evitando recompilar os testes GPIO/EXTI por uma declaração nova.

Passaram **150 casos**: as 135 regressões anteriores, a suíte RCC com
**251 checks**, 12 execuções nas taxas 1/1,5/2/2,5/3/Livre nos dois modos de
clock e duas recusas nativas de PLLON. Todos os casos RCC usam HSI 16 MHz;
168 MHz é recusado por este perfil até integrar rebase. As cinco observações
de PA0 são 563/813/1188/1313/1750 ns, com retenção nas duas primeiras,
reset nas duas seguintes e saída reprogramada na última. Os três testes
independentes do engine passaram no CTest. O pacote
`2026-12-21-arm-core-stm32-rcc-{campaign.json,evidence.zip}` verifica fontes
congeladas, firmware, artefatos, logs, objetos e hashes preservados, retendo
também os três casos iniciais. Foram reutilizados **110 objetos**. Nenhuma
DLL ou fonte nativa QEMU é redistribuída pelo pacote.

Ainda faltam clock dinâmico, demais periféricos, comparação diferencial,
ciclo de vida completo, licenças e desempenho sustentado. As etapas 0–11
permanecem em andamento e os binários preservados não são promovidos.

### Rebase racional nativo e ponte de frequência no Core — 21/12/2026

`cpu_clock.h` acrescenta uma **capacidade opcional versão 1**, obtida por
`lq_cpu_clock_api()`. A tabela checked v2 e seu layout continuam iguais.
Get/set operam na owner entre fatias concluídas; o modo legado recusa a
capacidade temporal com ENOTSUP. A DLL antiga, sem esse símbolo, continua
aceita pelo Core para o caminho fixo.

A mudança calcula um denominador comum para a nova razão e as frações dos
três relógios próprios: CPU, fronteira global e contador de instruções.
Reduz os denominadores das fases antes da combinação, preservando o instante
exato, sem arredondar a fração de ps nem cobrar ciclos/instruções. Estouro do
domínio numérico é recusado. A transação exige CPU única, owner, budget
contabilizado, ausência de dilatação e hold de warp; só então publica a razão
e propaga `clock_update_hz()` ao SysTick/DWT nativos. As mudanças continuam
separadas do pacing escolhido pelo usuário.

`CheckedCpuSession` descobre a capacidade pela DLL, e
`CheckedCpuScheduler::setFrequency()` confere a correspondência dos relógios,
o contador e a razão retornada. Rebaseia o relógio do Core com a mesma fase,
mantendo a origem da sessão, e rearma a próxima execução. Exige uma fronteira
de conclusão já contabilizada no instante aceito do Scheduler. O chamador
usa a owner fora dos locks de componente/Core e fora dos callbacks nativos.

O teste nativo troca 16 → 168 → 8 → 16 MHz, incluindo fase fracionária não
zero e WFI com SysTick armado. Confere contagem restante, clock do SysTick,
despertar, contadores intactos durante a troca, recusas sem alterar saídas,
owner estrangeira e snapshots: contexto de frequência incompatível é
recusado sem restaurar registradores; contexto atual com fase fracionária
salva/carrega corretamente. A primeira ampliação do teste esperava ENOSPC
na consulta de tamanho com buffer nulo; o contrato retorna sucesso e preenche
`needed`. Essa falha do teste ficou preservada antes da correção.

Na ponte MSVC/Core, firmware faz três escritas MMIO e cada commit muda a
frequência após contabilizar a instrução. As três bordas são **188/206/581 ns**,
conferidas por um oráculo `Fraction` independente; origem de 1000 ns apenas
soma esse deslocamento. O teste exige fase não zero nas trocas seguintes,
mantém os contadores e verifica retirada dos buffers. O backend em modo
legado e a DLL v2 anterior recusam a capacidade sem fallback temporal.

Passaram **164 casos do Core**: as 150 regressões anteriores e 14 casos de
frequência (12 racionais, cobrindo 1/1,5/2/2,5/3/Livre e duas origens, e duas
recusas legadas). Passaram também dois casos nativos finais, **nove casos
do cliente MSVC** e dois casos do Core novo contra a DLL antiga. O pacote
`2026-12-21-arm-core-frequency-{campaign.json,evidence.zip}` retém **183 casos**,
incluindo ensaios iniciais e a falha da expectativa de snapshot. Verifica
fontes congeladas antes dos builds, artefatos, objetos, traces e os cinco
hashes preservados. Foram reutilizados **111 objetos** na campanha Core final.

A DLL candidata tem hash
`f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`
e 199 exports (três APIs próprias e 196 herdados já inventariados). Fica no
diretório experimental local, sem promoção do Core de produção ou inclusão
de DLL/fontes QEMU no Git. A DLL anterior permanece intacta.

**O RCC ainda não usa a capacidade nova.** Seu perfil continua em HSI fixo:
faltam decodificar PLL/HSE/divisores e publicar a transação de registradores
e clock fora do lock do módulo, com seus eventos de readiness e periféricos.
Também seguem pendentes fila própria completa, demais IPs/arquiteturas,
recriação/unload, licenças e vazão sustentada. Esta entrega remove o pré-requisito
nativo do rebase, mas não conclui o RCC ou as etapas 0–11.

### Modelo próprio de RCC dinâmico validado — 21/12/2026

`lqemu_st_rcc_clock` foi integrado ao build do engine como biblioteca C11,
reutilizando os gates e resets de GPIO/SYSCFG. O modelo representa HSI/HSE,
PLL M/N/P/Q, seleção SW/SWS e divisores AHB/APB. SYSCLK, HCLK, PCLK1/PCLK2,
clocks de timers APB e PLL48 são razões inteiras reduzidas, sem arredondar Hz.
Os limites de SYSCLK/HCLK e barramentos são conferidos antes da publicação.
Esse clock físico continua separado da velocidade global 1,00x–3,00x/Livre.

As escritas produzem um candidato e efeitos de reset sem alterar o estado
publicado. O adaptador deverá primeiro aplicar a frequência na CPU e apenas
depois publicar o candidato e seus efeitos; uma recusa não pode deixar o RCC
anunciando uma frequência que a CPU não aceitou. A biblioteca já testa essa
separação; **a conexão transacional com o adaptador/Core ainda falta**.

Readiness usa prazos virtuais configuráveis, flags e interrupção RCC no CIR,
com limpeza W1C. HSE e PLL são processados na ordem de seus prazos, mesmo se
uma atualização atravessar ambos. Desligamento cancela o prazo. SWS fica
separado do evento de readiness para permitir a confirmação numa fronteira
de CPU contabilizada. Overflow de prazo e acessos recusados preservam estado,
candidato e efeitos. HSITRIM permanece apenas armazenado no modelo nominal.

O overlay experimental `engine/chips/stm32f405-clock.xml` conserva o perfil
base e acrescenta HSE de 8 MHz, IRQ RCC 5 e atrasos nominais de 500/1000/2000 ns
para HSI/HSE/PLL. Esses valores são parâmetros do modelo, sem alegação de
tolerância ou partida analógica. O compilador gera formato v3; o ensaio
verifica os clocks herdados, os três parâmetros e a associação IRQ/nome.
Os descritores existentes e o provider ARM aceito não foram alterados.

Passaram os quatro testes C de GPIO, EXTI, RCC fixo e RCC dinâmico. O novo
teste passou **4.154 verificações**, cobrindo as **1.024 combinações** dos
seletores AHB/APB, 168/42/84 MHz, duplicação dos clocks de timers, HCLK
fracionário, configurações PLL inválidas, cancelamentos, HSI reiniciado,
readiness atrasado e overflow atômico. O runner congela bytes e hashes antes
de configurar e compila a cópia congelada; a campanha final tem 481 entradas.
A primeira configuração falhou por entradas ausentes no congelamento do
runner; ficou retida antes da correção. O código novo compila sem warnings;
permanecem três warnings anteriores em RCC fixo/EXTI.

Evidências: `2026-12-21-arm-rcc-clock-model-{campaign.json,evidence.zip}`.
Não foi recompilada ou promovida DLL/Core de produção, nem foi repetida a
campanha anterior de 164 casos Core: esta validação é do modelo próprio.
Além da conexão ao Core, faltam os eventos de readiness no Scheduler,
propagação IRQ/SysTick pela integração, aceitação/recusa de HCLK fracionário
na capacidade nativa de Hz inteiros, FLASH/VOS/CSS/RTC/PLLI2S/baixo consumo,
demais IPs, lifecycle, licenças e desempenho sustentado. As etapas 0–11
continuam em andamento.

### RCC dinâmico ligado ao Core, firmware, GPIO e interrupções — 21/12/2026

`makeCheckedStm32ClockAdapter()` conecta o modelo próprio do registro anterior
ao `McuComponent` real. É uma fábrica experimental explícita: não instala um
perfil automaticamente no catálogo/UI. Os perfis fixos anteriores continuam
disponíveis, inclusive com o provider legado. O novo perfil exige HSI inicial
de 16 MHz, HSE e os três parâmetros de readiness no descritor, IRQ RCC válido
sem sobreposição com EXTI e a capacidade racional de frequência do provider.

A interface privada `CheckedClockSource` preserva a ABI dos plugins. Uma
escrita MMIO prepara o candidato sob o lock do componente; `afterIo()` libera
esse lock, aplica a frequência na owner e só então confirma registradores,
gates e efeitos de reset. Recusa descarta o candidato e encerra com falha
explícita, sem anunciar SWS ou resetar GPIO antes da aceitação da CPU.
Os ensaios frios verificam também descarte de mudança de HCLK, reset de GPIO
sem efeito em caso de recusa, token inválido, metadados inválidos e recusa
de HCLK fracionário com SWS preservado. A capacidade nativa atual recebe Hz
inteiros; o modelo C mantém as razões fracionárias sem fingir suporte nativo.

Readiness agora usa os wakeups normais de módulo do Scheduler. Os eventos
atualizam RDY/CIR e solicitam a troca pendente; a confirmação de SWS/HCLK
ocorre numa fronteira de CPU contabilizada, fora de callbacks nativos/locks
do Core. O driver agenda esse trabalho depois dos commits MMIO. Um hook
privado evita cobrar eventos adicionais aos perfis fixos. Há serviço nativo
com grant zero e uma única retentativa se a publicação de tempo concluído
for necessária; exige zero ciclos/instruções e resultado classificado.

O primeiro ensaio com IRQ expôs uma falha da integração: `idle()` podia
retornar zero ciclos após receber uma interrupção. O novo hook tentava
confirmar o clock na borda antiga, anterior ao instante aceito do Core,
e recebia EAGAIN (-11). A correção só agenda a confirmação após avanço
positivo numa borda já alcançada, ou diretamente numa borda atual igual
ao instante aceito. A execução seguinte contabiliza a fronteira correta;
não inventa ciclos para satisfazer a troca. A falha original ficou retida.

O firmware principal faz **16 → 168 → 84 → 8 → 16 MHz**, incluindo pedido de
PLL antes de RDY e redução de HCLK por HPRE. As quatro trocas ocorrem em
**3813/3956/4027/4777 ns**. Um oráculo independente com `Fraction` confirma os
instantes; quatro bordas PA0, medidas pelo circuito com resistor/terra,
confirmam a evolução da CPU sob os novos clocks. Os readbacks em SRAM
confirmam SWS e divisores. A origem de 1000 ns apenas desloca os resultados.
Mantém-se o custo experimental de uma instrução por ciclo, com
`cycles_per_instruction_exact=false`; não é aceite de latência real M4.

A segunda variante dorme em WFI com SysTick ativo. HSE e PLL produzem IRQ RCC
5, entregue como exceção 21 e limpa por CIR W1C, em **2250/4250 ns**. A troca
para 168 MHz em 4250 ns mantém o SysTick funcional; a exceção 15 é observada
e o firmware completa. Os traces repetem-se em **1/1,5/2/2,5/3/Livre**, com
origens 0 e 1000 ns. É precisão funcional sob os fatores solicitados, sem
alegação de velocidade sustentada no hospedeiro.

Parar antes de HSERDY agora desativa a fonte de clock e esquece os wakeups
do módulo. O teste continua a simulação até depois de todos os prazos e
confere que callbacks obsoletos ficam inertes e não rearmam readiness ou
trocas após a retirada da CPU. PLL inválido não publica CR/clock e resulta
em health Faulted com buffers retirados. O modo legado e o provider anterior
sem `lq_cpu_clock_api` recusam a inicialização do perfil dinâmico; os perfis
fixos continuam funcionando. O primeiro teste contra a DLL antiga presumiu
que modo racional implicava capacidade presente; essa expectativa falhou e
foi retida. O teste corrigido declara explicitamente a ausência da API e
verifica a recusa limpa nas duas origens, ainda em modo racional.

Passaram **195 casos Core**: **164 regressões** e **31 novos casos** (modelo
C, 24 execuções positivas com clocks/IRQ, duas recusas legadas, duas paradas
antecipadas e dois PLLs inválidos). A campanha final congelou **871 entradas**
antes do build, reutilizou **116 objetos** e passou novamente após a correção
da expectativa do teste. Passaram também os dois casos contra a DLL antiga.
`2026-12-21-arm-core-stm32-clock-{campaign.json,evidence.zip}` retém **403 casos**,
incluindo ensaios iniciais, duas campanhas completas e falhas. O analisador
confere fontes congeladas, traces, artefatos, objetos e os cinco hashes
protegidos. Os ZIPs com bytes de fontes ficam no diretório experimental local;
o Git recebe metadados/logs, sem DLL ou fontes QEMU.

Foi reutilizado o provider de hash
`f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`,
sem alteração de suas fontes vinculadas ou dos descritores-base. Core/DLL
de produção permanecem intactos. Ainda faltam FLASH/VOS/CSS/RTC/PLLI2S/baixo
consumo, demais periféricos e clocks consumidores, reset completo do chip,
integração final de catálogo, lifecycle global/recriação/unload, licenças,
demais arquiteturas e aceite sustentado do sistema inteiro. A integração
nominal do RCC avança as etapas 4/6/9; não conclui as etapas 0–11.

### TIM2/TIM3 próprios: contador, APB, IRQ e WFI no Core — 21/12/2026

O novo perfil `stm32f405-timers.xml` seleciona TIM2 de **32 bits** e TIM3 de
**16 bits**, ambos pelo mesmo modelo C de contador/update. A seleção é
explícita pelo parâmetro `checked-counter`: o descritor-base já lista outros
timers, cujas funções ainda não foram implementadas neste perfil. Endereço,
largura, índice, gate/reset e IRQ vêm dos metadados. A fábrica recusa largura
inválida, IRQ sobreposto e região que colida com outro módulo.

`engine/periph/.../tick_clock` acumula ciclos de entrada racionais em fronteiras
de ns do Core. A fração de **ciclo** é preservada ao mudar o clock; o cálculo
usa divisão inteira portátil e confere estouros, sem depender de ponto
flutuante ou tipos de 128 bits. O modelo consegue materializar intervalos
longos sem processar cada pulso. Reconfigurar RCC prepara também uma cópia
dos consumidores TIM; só depois da aceitação da CPU confirma clocks, gates,
resets e contadores. Uma recusa mantém os estados publicados anteriores.

`st_timer` implementa contagem ascendente/descendente, PSC buffered, ARR com
preload, UG, URS, UDIS, OPM, UIF W0C e IRQ de atualização por nível. ARR zero
bloqueia a contagem. O modelo mantém o clock de entrada em andamento e pausa
CNT/prescaler conforme CEN/gate; reset de periférico limpa os registradores
e conserva a fase da fonte. As escritas/leitura com gate desligado ou reset
mantido seguem o bloqueio já usado pelos demais IPs. Os limites do subconjunto
estão no header: captura/comparação, PWM, clock externo/slave/encoder, TRGO e
DMA seguem pendentes. Os registradores de controle dessas funções recusam
valores não suportados. Referência de comportamento: [RM0090 da ST, timers
gerais](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf).

O RCC habilita apenas os bits APB1 dos timers selecionados. O consumidor usa
o **kernel do timer APB1**, incluindo a regra de duplicação para PPRE diferente
de 1. O firmware inicia ambos, pede HSE/PLL e dorme em WFI. A sequência de
kernel é **16 → 8 → 84 → 42 MHz**. A última troca altera apenas PPRE: HCLK/CPU
permanece em **168 MHz**, enquanto os dois contadores passam a consumir 42 MHz.
Cada timer produz três IRQs, tratadas como exceções **44/45** (linhas 28/29),
limpa UIF e desliga CEN após a terceira. O firmware completa sem arena externa.

Um oráculo independente integra o clock de entrada com `Fraction`, a partir
dos instantes de CEN e das escritas RCC observadas. Ele calcula os seis prazos
de atualização e confere a publicação das IRQs na fronteira da CPU. Os prazos
relativos são **TIM2: 6742/10474/14283 ns; TIM3: 6926/10736/14545 ns**. Os traces
normalizados são idênticos em **1/1,5/2/2,5/3/Livre** e nas origens **0/1234 ns**.
A origem deslocada também confere a inicialização da fase comum dos timers.
Esses resultados seguem a granularidade de ns do Core e o custo experimental
de uma instrução por ciclo; a equivalência temporal em silício permanece como
critério de aceite pendente.

O Scheduler pode conservar um despertar conservador anterior quando um clock
fica mais lento. O primeiro teste supunha UIF em toda chamada de wakeup e
abortou com essa expectativa. A correção do observador separa os despertares
sem flag das atualizações reais: foram **TIM3 em 6873 ns** e **TIM2 em 8647 ns**,
seguidos do reagendamento e dos prazos corretos acima. A falha ficou retida,
com hash/metadados do dump local. Também ficaram retidos um erro de compilação
do teste por colisão com a macro Windows `small` e a recusa inicial que tentou
selecionar TIM1/APB2 do descritor-base, antes da seleção explícita do perfil.

O caminho de leitura usa `CheckedTimedModule`, capacidade privada que recebe
o instante aceito do Core; preserva a ABI pública de `QemuModule`/plugins.
Gates, resets mantidos, descarte da transação de frequência e três metadados
inválidos são conferidos antes da CPU. A parada em 3000 ns continua a simulação
além dos deadlines e exige callbacks antigos inertes, sem IRQ e com os buffers
retirados. O backend legado recusa o perfil dinâmico. O caminho comum atualizado
também passou duas recusas limpas contra a DLL antiga sem a API de clock.

Passaram **214 casos Core**: **195 regressões** e **19 novos casos** (três
execuções dos modelos/oráculo, 12 execuções positivas com dois timers,
duas paradas antecipadas e duas recusas legadas). O build final congelou
**883 entradas** e reutilizou **120 objetos**. Os modelos C passaram no GCC
e no MSVC; o clock de entrada passou **1.000 casos independentes** (4.016
verificações), e o timer passou **193 verificações**, além das regressões de
GPIO/EXTI/RCC. O RCC dinâmico ampliado passou **4.170 verificações**.

`2026-12-21-arm-core-stm32-timer-{campaign.json,evidence.zip}` conserva **234 casos
Core**, três campanhas dos modelos C, fontes congeladas por hash, logs,
artefatos, oráculo e dados da falha de build. Os ZIPs com bytes de fontes e o
dump ficam no diretório experimental local; o Git recebe metadados/logs.
Os cinco hashes protegidos e as fontes vinculadas do provider ARM continuam
intactos. Foi reutilizada a DLL candidata de hash
`f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`.

O avanço liga um consumidor APB real ao RCC e à fila do Core. As etapas seguem
abertas para demais funções dos timers, UART/SPI/I2C/ADC/DMA, reset completo,
catálogo/UI, segundo chip por descritor, fila e lifecycle global, licenças e
desempenho sustentado de todo o sistema. A passagem dos fatores configurados
é validação funcional; o aceite de vazão 3x/Livre requer benchmark próprio.

### Comparação/PWM e produtores AF: três pinos no circuito real — 21/12/2026

`st_timer` ganhou os quatro canais de saída: frozen, ativo/inativo no match,
toggle, níveis forçados e PWM1/PWM2, com polaridade CCER e CCR buffered. O
modelo cobre contagem ascendente/descendente, compare IRQ e geração CCxG;
o próximo despertar combina comparação e update, mantendo a materialização
em lote dos pulsos silenciosos. O default CCR=0 agora também produz os flags
CCxIF no wrap, conforme o comportamento de comparação. Os testes antigos
de contador passaram a conferir UIF por máscara e continuam recusando os
controles de funções ainda não suportadas.

No modelo próprio, PWM1 ascendente usa CNT < CCR; descendente usa CNT <= CCR.
Isso conserva o pulso de um tick com CCR=0 na direção descendente. Habilitar
CCER pode dirigir a saída antes de CEN, mantendo o primeiro pulso mais longo
quando há instruções entre os dois writes. Esses casos, saturação, polaridade,
preload, quatro canais, larguras 16/32, flags e IRQs passaram **90.711
verificações C**. Referência: [RM0090 da ST, PWM edge-aligned e
capture/compare](https://www.st.com/resource/en/reference_manual/rm0090-stm32f407-advanced-armbased-32bit-mcus-stmicroelectronics.pdf).

`makeCheckedStm32PwmAdapter()` constrói os produtores a partir das rotas AF do
descritor binário. O perfil `stm32f405-pwm.xml` herda os timers selecionados e
as rotas já existentes do pacote. MODER/AFR escolhem o produtor; OTYPER/pulls
continuam no GPIO. ODR não substitui a saída AF. AF sem produtor selecionado
fica sem drive; metadados ambíguos/inválidos são recusados. O cache de saída
é atualizado no write, no despertar do timer e na confirmação RCC, antes da
atualização elétrica do `McuComponent`. A ABI pública de módulos/plugins
permanece igual. Os perfis anteriores continuam disponíveis.

O firmware real produz PWM1 em **PA0/TIM2_CH1** e **PA6/TIM3_CH1**, e PWM2 em
**PA1/TIM2_CH2**. Cada pino está ligado a um resistor e terra no circuito do
Core. Um observador settled lê as tensões em passos de 1 ns e conserva todas
as transições; o firmware também lê os níveis físicos pelo IDR. O teste frio
confere AF incorreto, ODR independente, open-drain, pull-up, retenção com gate
desligado e liberação da saída por reset mantido.

Há duas variantes de firmware: IRQ de update e IRQ de comparação, ambas na
linha 28/exceção 44, com WFI e três atendimentos. No primeiro atendimento, o
firmware escreve CCR1=7 com preload e muda apenas PPRE, conservando a CPU em
168 MHz e passando o kernel dos timers de 84 a 42 MHz. A confirmação de CCR
ocorre no update seguinte: na variante compare isso acontece antes do primeiro
UEV; na variante update, a escrita ocorre depois do primeiro UEV e só vale no
segundo. O teste também escreve ODR=0 enquanto os produtores AF estão ativos.

`checked_pwm_oracle.py` integra as razões do clock de entrada com `Fraction`
e calcula CNT, updates e a carga dos CCR a partir das escritas observadas.
Deriva as formas de onda sem reproduzir o algoritmo de eventos do IP.
Confere **15 transições** no modo update e **13** no modo compare, com os
mesmos níveis e diferença máxima de 1 ns na observação elétrica. Os deadlines
de IRQ são **8046/11748/15558 ns** (update) e **6712/11944/15754 ns** (compare),
com publicação antes do próximo ciclo da CPU. Os pulsos iniciais aparecem
em **2125 ns**, antes de CEN em **2250 ns**, e **3125 ns**, antes de CEN em
**3188 ns**. Os traces normalizados são iguais em **1/1,5/2/2,5/3/Livre** e
nas origens **0/1234 ns**.

Parar em 3000 ns mantém a saída latched, retira os buffers e deixa callbacks
antigos inertes. Passaram também as recusas do perfil dinâmico no backend
legado e dois casos do caminho comum atualizado contra a DLL antiga sem a
capacidade de clock. O ensaio C final compilou sem os dois warnings novos
de indentação; os três warnings anteriores de RCC fixo/EXTI continuam retidos.

Passaram **243 casos Core**: **214 regressões** e **29 novos casos** (um IP,
24 execuções positivas com circuito, duas paradas e duas recusas legadas).
O build final congelou **888 entradas** e reutilizou **122 objetos**. Os
modelos passaram no GCC e no MSVC. O pacote
`2026-12-21-arm-core-stm32-pwm-{campaign.json,evidence.zip}` retém **250 casos
Core**, duas campanhas C, os oráculos e metadados/logs. Os bytes completos
das fontes congeladas ficam localmente. Os cinco hashes protegidos e as
fontes do provider continuam intactos; foi reutilizada a DLL ARM candidata
de hash `f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`.

Captura de entrada, filtros, centro alinhado, modos slave/encoder/externo,
TRGO, DMA, demais periféricos, reset completo, catálogo/UI e segundo chip
seguem pendentes. Também permanecem os critérios globais de fila/lifecycle,
licenças, equivalência temporal em silício e desempenho sustentado. A passagem
dos seis fatores é prova funcional em tempo virtual, sem aceite de vazão 3x
do sistema inteiro. As etapas continuam abertas.

## Captura STM32 a partir do estado elétrico aceito — 21/12/2026

O perfil experimental `stm32f405-capture.xml` acrescenta captura TIM2/TIM3
às rotas AF usadas por PWM. O modelo próprio `st_timer` implementa TI
direto/pareado, os 16 filtros, CKD /1, /2 e /4, ICPSC /1, /2, /4 e /8,
bordas positiva/negativa/ambas e overcapture. CCR é somente leitura em captura;
sua leitura limpa CCxIF e preserva CCxOF, que é W0C. CCxS fica protegido
enquanto CCxE estiver habilitado. As referências são o
[RM0090, captura de entrada](https://www.st.com.cn/resource/en/reference_manual/rm0090-stm32f405415-stm32f407417-stm32f427437-and-stm32f429439-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=610)
e a [tabela de filtros](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=693).
ICF=0 usa amostragem em fDTS: um pulso entre amostras não cria captura.
O modelo usa amostragem nominal, sem atraso adicional de sincronização do silício.

A sessão fornece os pads depois de o passo elétrico ser aceito e a
convergência final terminar. O hook privado `CheckedAcceptedInputs` atualiza
modelos e deadlines sob os locks do Core/componente, sem chamar a CPU nativa.
Valores provisórios que mudam antes dessa confirmação não produzem bordas.
Falhas são propagadas na próxima fronteira de CPU, fora desses locks.
A ABI pública de plugins não muda. Duas rotas AF simultâneas para a mesma
TI são recusadas; não se inventa uma combinação elétrica entre pads.

O firmware usa PA0 como entrada AF1, CC1 direto em subida e CC2 pareado em
descida. Há variantes com filtro N=8, prescaler /2 e ambas as bordas com
overcapture. Um pulso de 10 ns precede três pulsos válidos. O clock do timer
muda de 16 para 8 MHz sem alterar a CPU de 16 MHz; a primeira ISR o retorna
a 16 MHz, inclusive durante a qualificação do filtro na variante N=8.
`checked_capture_oracle.py` enumera os instantes de amostragem com `Fraction`
a partir das transições RCC observadas, conferindo CNT/CCR e IRQ sem usar
os deadlines calculados pelo IP. A comparação entre fatores de execução usa
os mesmos timestamps virtuais, conforme a exigência global para MCU, FPGA,
CLP e instrumentos.

Passaram **298 casos Core**: as **243 regressões anteriores** e **55 novos**
(um IP, 48 execuções positivas com circuito, duas paradas, duas recusas de
rotas ambíguas e duas recusas legadas). Os traces normalizados são idênticos
em **1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**. A captura normal
produz CCR **66/86/150/182/246/278**. Com N=8, a primeira captura é em
**10937 ns**, com CCR=73; a descida, já retimada durante a qualificação,
fica em **12688 ns**, com CCR=89. Overcapture substitui CCR=66 por **67**
em **10187 ns**, preservando CC1OF até a limpeza explícita. A publicação
observada das IRQs ficou a até **1 ns** dos deadlines nominais neste ensaio.

O teste frio confirma que uma transição provisória não aceita não captura,
AF incorreta não alimenta TI e a leitura de CCR limpa IF. Parar antes dos
pulsos retira os buffers e deixa callbacks antigos inertes. Dois casos do
caminho comum atualizado também passaram contra a DLL histórica sem API
de clock. A primeira campanha reteve dez falhas do teste frio por leitura
sem timestamp; foi corrigida somente a chamada do teste para a interface
temporal exigida, antes das campanhas aprovadas.

As três campanhas C passaram, com **6.377 verificações de captura** por
execução, além das regressões de contador/PWM e do oráculo de clock.
O build Core final congelou **894 entradas** e reutilizou **112 objetos**;
o snapshot C aceito tem **498 entradas**. O pacote
`2026-12-21-arm-core-stm32-capture-{campaign.json,evidence.zip}` retém
**322 casos Core**, incluindo a campanha inicial reprovada e os dois casos
contra o provider antigo, três campanhas C e os oráculos/metadados/logs.
Os arquivos completos de fontes congeladas permanecem locais. A DLL
candidata `f01df128d0162248af744ccee32f91fbf36f85c4aea23cd4eb694236e40290c2`,
suas fontes vinculadas e os cinco hashes protegidos foram preservados.

Continuam pendentes centro alinhado, slave/encoder/clock externo, TRGO/DMA,
demais periféricos, reset completo, catálogo/UI e segundo chip. Permanecem
abertos os aceites globais de lifecycle/fila, licenças, equivalência temporal
em silício e vazão sustentada. Esta integração não encerra a etapa 9 nem
comprova aceleração sustentada de 3x do sistema inteiro.

## PWM STM32 com centro alinhado e CMS — 21/12/2026

O mesmo modelo `st_timer` e o mesmo adaptador PWM do Core passam a aceitar
centro alinhado CMS1/2/3. O perfil `stm32f405-center.xml` seleciona as rotas
existentes, sem criar uma implementação por chip. A referência funcional é
o [RM0090, contador com centro alinhado](https://www.st.com.cn/resource/en/reference_manual/dm00031020-stm32f405415-stm32f407417-stm32f427437-and-stm32f429439-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=601).
DIR acompanha a direção do contador e é somente leitura enquanto CMS está
ativo. Updates nas duas extremidades carregam PSC/ARR/CCR; UDIS mantém os
shadows e a contagem alternada, enquanto OPM para no próximo update habilitado.
As flags de comparação de saída respeitam a direção selecionada por CMS;
captura de entrada e CCxG não são filtrados por essa seleção.

A passagem de borda para centro exige contador desabilitado e preservação
de DIR durante a seleção de CMS. Escritas CNT=0 ou CNT=ARR atualizam a
direção sem gerar UIF. Um novo ARR carregado na extremidade superior não
transporta CNT artificialmente para esse novo valor. Períodos completos sem
observadores são agrupados, preservando flags e paridade do modo toggle.

O teste C usa uma referência independente por tick de entrada para os três
CMS, quatro canais, oito modos OC, PSC, CCR nas extremidades e além de ARR,
subida/descida e avanço agrupado. Inclui sombras nas duas extremidades,
UDIS/OPM/URS, mudança de frequência com fase parcial e captura nas duas
direções. O ensaio Core aplica PWM1/PWM2 a PA0/PA1/PA6 por AF e resistores,
com IRQ de comparação ou update, WFI, alteração do preload CCR e retiming
de APB sem alterar a CPU. `checked_center_oracle.py` enumera ticks com fase
racional e confere níveis elétricos, leituras CR1/CNT/SR e deadlines de IRQ.

Passaram **375 casos Core**: **298 regressões** e **77 novos casos** (72
execuções com circuito, duas paradas, duas recusas legadas e um IP). Os traces
normalizados coincidem em **1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**.
O oráculo verifica nove leituras CR1/CNT/SR por execução e observa **16/13/9
transições** nos modos de IRQ CMS1/2/3, respectivamente. Os deadlines são
**9274/14482/21340 ns**, **6875/15244/22101 ns** e **6875/9910/15244 ns**.
Usando IRQ de update, os três CMS têm dez transições elétricas iguais e
deadlines **8131/11435/14864 ns**. O CCR1=7 é carregado na extremidade de
**10292 ns** em CMS1, **9148 ns** em CMS2/3 e **11435 ns** com IRQ de update.
A observação elétrica conserva os níveis com diferença máxima de 1 ns.

As duas campanhas C passaram; a final tem **7.476.427 verificações de centro
alinhado**, além das regressões de captura, PWM de borda, contador e clock.
O warning novo de indentações do primeiro teste foi corrigido; permanecem
somente os três anteriores de RCC fixo/EXTI. O build Core final congelou
**898 entradas** e reutilizou **124 objetos**. O snapshot C final tem **502
entradas**. O pacote `2026-12-21-arm-core-stm32-center-{campaign.json,evidence.zip}`
retém **388 casos Core**, duas campanhas C e os oráculos/metadados/logs.
Inclui dois casos contra a DLL histórica sem capacidade de clock. As fontes
congeladas completas permanecem locais. A DLL ARM candidata, suas fontes
vinculadas e os cinco artefatos protegidos mantiveram seus hashes.

Continuam pendentes slave/encoder/clock externo, TRGO/DMA, demais periféricos,
reset completo, catálogo/UI, segundo chip e os aceites globais de lifecycle,
licenças, equivalência em silício e desempenho sustentado. A passagem funcional
nos seis fatores não comprova vazão sustentada de 3x. As etapas seguem abertas.

## Entradas TI, slave e encoder STM32 no Core — 21/12/2026

O modelo próprio `st_timer` acrescenta SMCR, TIF/TIE/TG, clock externo modo 1
por TI1/TI2 ou detector de bordas TI1, reset, gated, trigger e encoder SMS1/2/3.
As entradas usam os filtros existentes e a amostragem do estado elétrico aceito.
ICPSC e CCxE afetam a captura, sem dividir ou bloquear o clock slave/encoder.
DIR é controlado pelo decoder em encoder. O prescaler PSC continua ativo,
incluindo seu resíduo durante pausas por gate. One-pulse pode ser rearmado por
novo disparo externo. A troca de TS com um modo slave ativo exige desabilitá-lo
antes; gated com TI1 edge detector e bits ainda não implementados são recusados.

A referência é o [RM0090, TIM2 a TIM5](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=634).
Para a seleção do encoder, usa-se também a
[correção confirmada pela ST](https://community.st.com/stm32-mcus-products-25/has-there-been-any-changes-to-timx-smcr-in-stm32f407-series-mcus-122444):
SMS=1 conta nas bordas de TI1, SMS=2 nas de TI2 e SMS=3 nas duas, resolvendo
a inconsistência entre trechos antigos do manual. A direção é avaliada também
nas transições do canal que não gera contagem. Duas transições qualificadas
no mesmo instante não recebem uma ordem fictícia: CNT/DIR são preservados e
o diagnóstico `encoder_ambiguous` é incrementado. Esse caso não tem aceite de
equivalência com a resposta física do silício a entradas ambíguas.

O reset captura o contador anterior antes de reinicializá-lo, para medição de
período. Em clock externo/encoder, a captura segue a contagem do pulso na
convenção nominal do modelo. O gate abre depois da amostragem de sua entrada;
na borda de fechamento, o tick que já estava habilitado é materializado.
Não há modelo adicional de latência de sincronização do silício.

O perfil `stm32f405-slave.xml` reutiliza o adaptador de captura e os mesmos
modelos, sem acrescentar API pública. O firmware recebe quadratura elétrica
em PA0/PA1, dirige PWM em PA2, atende IRQ28 e termina o ensaio pelo SysTick.
Os casos incluem encoder nos três modos, filtro N=8, inversão de TI1, reset,
gate, trigger, clock externo e one-pulse. O clock do timer passa de 16 para
8 MHz e retorna a 16 MHz na primeira ISR, mantendo a CPU em 16 MHz.
`checked_slave_oracle.py` usa amostragem por tick com fase `Fraction` e uma
tabela de posição em quadratura independente, conferindo leituras CR1/CNT/SR,
registros da ISR na SRAM, IRQs e níveis elétricos de PWM.

Passaram **500 casos Core**: **375 regressões** e **125 novos** (120
execuções positivas com circuito, duas paradas, duas recusas legadas e um IP).
Os traces completos normalizados, incluindo SRAM e leituras, coincidem em
**1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**. Na sequência de duas voltas
para frente e uma para trás, os modos encoder 1/2 terminam em **CNT=2** e
encoder 3 em **CNT=4**. O filtro N=8 mantém o mesmo resultado; inverter TI1
inverte o sentido, com **CNT=2** após os wraps em ARR=5. O clock externo
conta três pulsos válidos e rejeita o pulso de 10 ns entre amostras.
O one-pulse atende três disparos, gera sete transições elétricas no ensaio
e termina parado em **CNT=0**. O erro máximo da observação elétrica é **1 ns**;
a publicação das IRQs ocorre até o próximo ciclo da CPU de 16 MHz.

As duas campanhas C passaram; a final inclui **99.987 verificações de slave/
encoder**, além das regressões anteriores. Foram conferidos 16 filtros,
polaridades, ambos os TIs, PSC/ICPSC, fase de gate, URS, TIF/TG, rearmamento
de OPM, mudança controlada de TS e transição simultânea sem ordenação inventada.
O build Core final congelou **902 entradas** e reutilizou **124 objetos**;
o snapshot C final tem **506 entradas**, sem warnings novos. O pacote
`2026-12-21-arm-core-stm32-slave-{campaign.json,evidence.zip}` retém **517 casos
Core**, duas campanhas C e os oráculos/metadados/logs. Inclui dois casos contra
a DLL histórica sem API de clock. Os ZIPs completos de fontes ficam locais.
A DLL ARM candidata, suas fontes vinculadas e os cinco artefatos protegidos
mantêm os hashes anteriores.

ETR, conexões ITR/TRGO e sincronização mestre/slave, demais periféricos, DMA,
reset completo, catálogo/UI e segundo chip seguem pendentes. Também continuam
abertos lifecycle/fila, licenças, equivalência temporal em silício e vazão
sustentada. Esta campanha não encerra a etapa 9 nem o aceite global de 3x.

## ETR, filtro, clock externo e limpeza de OCREF — 21/12/2026

O perfil experimental `stm32f405-etr.xml` reutiliza o adaptador de captura.
O modelo próprio acrescenta ETP, ETPS /1, /2, /4 e /8, os 16 filtros ETF,
clock externo modo 2, ETRF como TRGI no modo 1/reset/gated/trigger e OCxCE.
ETPS precede ETF, conforme o
[RM0090, bloco de entrada ETR](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=607).
O modelo usa um divisor binário por bordas ativas; o MSB produz ETRP, com
fase zero ao vincular a entrada. **Essa fase inicial é uma convenção nominal,
sem aceite de equivalência em silício.** A frequência dividida e a amostragem
são verificadas, mas não substituem essa validação física. Não há latência
adicional de sincronização modelada. Como o divisor precede o filtro, um
pulso estreito pode alterar sua fase mesmo quando seria rejeitado em /1.

OCxCE força OCREF a zero e mantém a limpeza após ETRF cair, até um update
habilitado. ETRF ainda alto mantém a saída limpa nas atualizações seguintes;
UDIS impede a liberação. Modos OC forçados ignoram a limpeza. ECE e ETPS
devem estar desabilitados para essa função. As combinações com TI permitem
gate, reset e trigger usando um clock ETR separado. ECE prevalece sobre o
clock de modo 1 quando ambos estão habilitados, sem contagem dupla.
Em bordas qualificadas simultâneas, aplica-se o controle TI antes do pulso
externo; a captura associada ao reset preserva o contador anterior.

As rotas AF agora incluem ETR como entrada e preservam aliases legítimos de
CH1/ETR no mesmo pad/AF. ETR não sobrescreve o produtor GPIO. Selecionar dois
pads para a mesma entrada é recusado antes de publicar o snapshot. O hook
continua usando somente o estado elétrico aceito, sem chamada nativa sob os
locks do Core. Perfis sem uso de ETR não agendam amostragens extras dessa entrada.

O firmware usa PA0 para ETR, PA1 para TI2 e PA2 para PWM. Há dezesseis
variantes: modo 2, três divisões adicionais, filtro, polaridade invertida,
modo 1 por ETR, reset/gated/trigger, limpeza nos dois alinhamentos, três
combinações com TI2 e prioridade ECE. O clock APB muda com a CPU mantendo
16 MHz. `checked_etr_oracle.py` enumera os ticks de amostragem, mantém o
divisor antes do filtro e confere CR1/CNT/SR, SRAM da ISR, IRQs e níveis
elétricos. O ensaio termina por SysTick, independente do timer observado.

Passaram **699 casos Core**: **500 regressões** e **199 novos** (192
execuções positivas, duas paradas, duas recusas de pads ambíguos, duas recusas
legadas e um IP). Os traces normalizados, incluindo SRAM e leituras, coincidem
em **1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**. Modo 1 e modo 2 em
/1 terminam em CNT=4, com três IRQs de comparação. O filtro N=8 preserva
esse resultado. No ensaio nominal, /2, /4 e /8 terminam em CNT=3/4/2.
Gated por ETR atende 32 IRQs; as combinações de reset/gate/trigger por TI2
terminam em CNT=3, com o clock vindo de ETR. A limpeza de PWM gera oito
transições no alinhamento de borda e dezenove no centro. A observação
elétrica conserva os níveis com diferença máxima de **1 ns**; as IRQs são
publicadas até o próximo ciclo de CPU.

As três campanhas C completas passaram, chegando a **149.411 verificações
de ETR** na versão final. Incluem avanço agrupado versus observação por tick
para todos os modos OC, nos dois alinhamentos, preservando a liberação da
limpeza e a paridade de toggle. Duas campanhas parciais adicionais passaram
em diretórios novos. O script agora seleciona no CTest somente os alvos que
compilou; `--timers` e `--pwm` não tentam executar os testes dos níveis seguintes.
Permanecem apenas os três warnings anteriores de RCC fixo/EXTI.

O build Core final congelou **906 entradas** e reutilizou **126 objetos**.
O snapshot C aceito tem **510 entradas**. O pacote
`2026-12-21-arm-core-stm32-etr-{campaign.json,evidence.zip}` retém **724 casos
Core**, cinco campanhas C e os oráculos/metadados/logs. Inclui dois casos
contra a DLL histórica sem capacidade de clock. Os ZIPs completos de fontes
ficam locais. A DLL ARM candidata, suas fontes vinculadas e os cinco
artefatos protegidos mantêm os hashes anteriores.

Conexões ITR/TRGO e sincronização mestre/slave, demais periféricos, DMA, reset
completo, catálogo/UI e segundo chip continuam pendentes. A fase física de
ETPS e a latência de sincronização ainda precisam de validação; também seguem
abertos lifecycle/fila, licenças e vazão sustentada. A campanha funcional não
encerra a etapa 9 nem comprova aceleração sustentada de 3x do sistema inteiro.

## Timers conectados por ITR/TRGO e metadados — 21/12/2026

O modelo próprio acrescenta CR2/MMS0..7, níveis e strobes TRGO e entradas
ITR. `st_timer_link` coordena até quatro timers em uma transação: avança todos
até a próxima fronteira, recolhe os sinais dos produtores e depois atualiza
os escravos. Fanout não depende da ordem das rotas. Um erro preserva o grupo
inteiro e os resultados de leitura. Overflow de sequência e propagação de
tempo zero que não converge são recusados, sem descartar ou ordenar bordas
artificialmente. A referência é o
[RM0090, sincronização de timers](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=626).

MMS pode selecionar UG/reset, enable, update, compare pulse ou OC1REF..OC4REF.
Compare/capture continua gerando strobes com CC1IF já setado; OCREF independe
de CCxE e da polaridade aplicada ao pad. Strobes consecutivos mantêm sequências
distintas mesmo quando o nível permanece alto. O modelo nominal usa largura
de um tick do clock de entrada e retransmissão de reset slave após um tick;
**essas latências não possuem aceite de equivalência em silício**. MSM e
captura por TRC continuam recusados. Uma troca de MMS cancela strobes pendentes
da seleção anterior, evitando pulsos fantasmas no novo OCREF selecionado.

O perfil `stm32f405-linked.xml` define TIM2 ITR2 vindo de TIM3 e TIM3 ITR1
vindo de TIM2 por parâmetros `itrN-timer-index`. O adaptador valida fontes
selecionadas, nomes, referências e autoligações, sem codificar essa matriz
como uma regra fixa de chip no C++. Um único wakeup líder acompanha a menor
fronteira do grupo, incluindo sinais internos sem saída GPIO ou IRQ habilitada.
RCC, MMIO e snapshots de pads usam a mesma ordem de eventos. As mudanças de
clock são preparadas para o grupo e publicadas depois da confirmação da CPU.
Perfis sem rotas mantêm o caminho individual e não observam TRGO ocioso.

O firmware conecta TIM2 a TIM3 ITR1, observa PA0/PA6, atende IRQ29 e termina
por SysTick. As variantes exercitam update com clock/reset/trigger/gate,
enable com trigger/gate, três UGs manuais, compare pulse, quatro OCREFs e
PWM mestre com centro alinhado. APB é retimado durante a execução com CPU
mantida em 16 MHz. O oráculo independente `checked_link_oracle.py` enumera
ticks simultâneos e aplica depois os snapshots de disparo, conferindo os
níveis elétricos, SRAM da ISR, leituras CR1/CNT/SR e IRQs do escravo.

Passaram **874 casos Core** na campanha aceita: **699 regressões** e **175
novos casos** (168 execuções com circuito, duas paradas, duas recusas de ITR
sem conexão, duas recusas legadas e um IP). Os traces completos normalizados
coincidem em **1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**. O reset de
software produz três IRQs confirmadas por handshake na SRAM. Update como
clock externo produz quatro IRQs no escravo; compare pulse produz cinco.
OC2REF/OC3REF/OC4REF funcionam com seus canais de pad desabilitados. O mestre
em centro alinhado gera 23 transições elétricas no ensaio. O oráculo confere
as leituras e a SRAM, com diferença máxima de **1 ns** nos níveis observados
e publicação de IRQ até o próximo ciclo da CPU.

As quatro campanhas C retidas incluem duas falhas iniciais: uma expectativa
incorreta sobre armar um gate durante UG ainda alto e um defeito reproduzido
de strobe pendente após troca de MMS. A primeira foi corrigida no teste; a
segunda no modelo. A campanha C final passou **7.188 verificações de ligação**,
além das regressões anteriores. Inclui fanout com rotas permutadas, strobes
consecutivos, captura CC1, reset/gates/clocks, rollback e overflow. Permanecem
somente os três warnings anteriores de RCC fixo/EXTI.

O build Core aceito congelou **912 entradas** e reutilizou **133 objetos**;
o snapshot C final tem **516 entradas**. O pacote
`2026-12-21-arm-core-stm32-link-{campaign.json,evidence.zip}` retém **1.771 casos
Core**, quatro campanhas C e os oráculos/metadados/logs. São duas campanhas
Core completas, a inicial de 21 casos e dois casos com a DLL histórica sem
capacidade de clock. As fontes completas congeladas ficam locais. A DLL ARM
candidata, suas fontes vinculadas e os cinco artefatos protegidos preservam
os hashes anteriores.

MSM, captura TRC, aceitação física das latências de sincronização, fase de
ETPS, demais periféricos, DMA, reset completo, catálogo/UI e segundo chip
continuam pendentes. Também seguem abertos lifecycle/fila, licenças e vazão
sustentada. Esta integração não encerra a etapa 9 nem o aceite global de 3x.

## Etapas 6/7/9: entradas aceitas antes da publicação elétrica (21/12/2026)

**[C]** A leitura dos pads aceitos estava dentro da publicação do stable step.
Um modelo próprio podia alterar sua saída nesse callback, depois da solução
elétrica, sem atualizar o cache de pinos do MCU. Instrumentos e consumidores
podiam observar a solução anterior até uma fronteira posterior da CPU.
Esta é uma lacuna identificada no código; não há medição anterior/posterior
da latência com o mesmo novo firmware, nem conclusão sobre a regressão de IRQ.

O Scheduler agora possui uma fase opcional para reconciliar as entradas
aceitas, depois do commit e da convergência elétrica e antes dos instrumentos
e dos timers de CPU/amostragem. Se o modelo mudar uma saída, o MCU atualiza
seus pinos e marca o circuito para nova solução **no mesmo timestamp**.
O Scheduler repete a leitura e a solução para componentes acoplados, limitado
pelo teto de iterações não lineares. Sem convergência, retém o trabalho e a
amostra pendente e não publica a solução provisória. Passos rejeitados não
entregam entradas aos modelos. A fase não executa chamadas da CPU nativa.
Pinos isolados mantêm o mecanismo existente de atualização visual diferida.

**[M]** A campanha final passou **886 casos**: as 874 regressões e 12 novos
casos com ETR inicialmente alto e TIM2 parado em PWM. O firmware habilita
OC3CE depois de estabelecer a saída alta. A borda de subida foi observada
em **1.375 ns**, e a habilitação do clear e a borda de descida ocorreram
em **1.500 ns**, com amostragem de **1 ns**. Os resultados normalizados
coincidem em **1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**.
Os testes do Scheduler também cobrem a solução inicial, realimentação com
várias rodadas, recusa de passo, bloqueio de publicação sem convergência e
retenção/retomada da amostra.

A auditoria conferiu **53 modos** com os oráculos independentes anteriores
de PWM, captura, centro alinhado, TI slave/encoder, ETR e ITR/TRGO, além do
novo caso de clear. O pacote
`2026-12-21-arm-core-accepted-inputs-{campaign.json,evidence.zip}` retém
**1.762 casos**: a primeira rodada de 874, a final de 886 e duas recusas
corretas da DLL histórica sem API de clock. A DLL candidata, suas fontes
vinculadas e os cinco artefatos protegidos mantêm os hashes anteriores.
As fontes completas congeladas permanecem locais; o pacote contém apenas
metadados, logs e os scripts de auditoria/oráculos.

Para acelerar as próximas integrações, o runner configura um único alvo
`checked_mcu_campaign`, composto exatamente pelos testes selecionados.
Isso permite ao MSBuild percorrer um só grafo e compilar testes independentes
em paralelo, reutilizando os objetos comuns. O runner registra a duração
de cada comando. Nesta rodada incremental, foram congeladas **912 entradas**,
reutilizados **130 objetos**, e o build levou **52,41 s**, além de **10,58 s**
de configuração. Esses números não constituem comparação de builds idênticos
nem benchmark da velocidade de simulação.

A mudança atende à precisão temporal exigida em todas as velocidades e
atua no Scheduler comum do Core. O ensaio elétrico novo cobre STM32; o aceite
completo de gráficos e cenários mistos MCU/FPGA/CLP continua pendente.
Demais periféricos, DMA, reset completo, catálogo/UI, segundo chip, licenças,
lifecycle/fila e vazão sustentada continuam abertos. As etapas 0–11 e o
objetivo global de 3x ainda não estão concluídos.

## Etapas 7/9: captura interna TRC nos quatro canais (21/12/2026)

`CCxS=11` agora seleciona a captura a partir de um ITR conectado e selecionado
por TS, nos quatro canais. A fonte continua sendo uma rota do descritor,
sem conexão fixa entre TIM2 e TIM3 no modelo C. A entrega usa a mesma
fronteira cronológica do grupo TRGO/ITR, inclusive para strobes consecutivos
que mantêm o nível alto. A assinatura da API de CPU e a DLL nativa candidata
permanecem iguais.

O caminho TRC entra depois do filtro/detector de bordas dos pads, conforme
o [RM0090, figura 159 e registradores CCMR](https://www.st.com/resource/zh/reference_manual/DM00031020.pdf#page=610).
Não exige TI externo nem usa o filtro/polaridade de TI. Mantém CCxE,
ICxPSC em 1/2/4/8, captura do contador, IRQ, CCxOF e limpeza de CCxIF ao ler
CCR. Captura também com CEN desligado; o gate de clock e o reset suspendem
a captura. CCxG continua permitindo captura por software sem passar pelo
prescaler. Selecionar TRC sem um ITR válido ou trocar TS para uma fonte
incompatível é recusado preservando o estado.

A ordem simultânea escolhida pelo modelo é explícita: captura antes do
reset slave e depois do incremento por clock externo. **Essa ordem e as
latências internas continuam nominais, sem aceite de equivalência em silício.**
TRC pode alimentar compare pulse/MMS3 e outro escravo sem passar por GPIO
ou leitura da CPU. O adaptador deixa de tratar TRC como um pedido de pad TI;
um teste liga dois pads alternativos do mesmo TI e confirma que isso não
torna a entrada interna ambígua.

**[M]** As duas campanhas C passaram, com **133.598 verificações** de ligação
na final, além das demais suítes de GPIO/EXTI/RCC/timers e do oráculo racional
de clock. Cobrem quatro canais, 16 filtros de TI que não afetam TRC, três
configurações de polaridade, quatro prescalers, 16/32 bits, overcapture,
leitura/limpeza de CCR, captura parada, gate/reset, recusa transacional e
cascata de três timers. Avançar o grupo de uma vez ou a cada ns produz o
mesmo estado na cascata.

Passaram **1.130 casos Core**: **886 regressões**, **240 execuções novas**
(20 modos TRC em seis velocidades e duas origens), duas recusas de TRC sem
ITR e duas paradas com TRC selecionado. Os modos incluem os quatro canais
com prescalers 1/2/4/8 e combinações com reset, clock externo, gated e trigger.
O firmware atende IRQ29, lê CCR na ISR e registra o resultado na SRAM.
O oráculo independente acompanha contador, capturas, flags, IRQs, leituras,
SRAM e níveis elétricos durante a mudança de APB. Traces normalizados iguais
em **1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**; tolerância elétrica
de 1 ns e publicação de IRQ até o próximo ciclo da CPU.

O pacote `2026-12-21-arm-core-stm32-trc-{campaign.json,evidence.zip}` registra
**1.173 casos Core**: 41 iniciais, 1.130 finais e duas recusas corretas da
DLL histórica sem API de clock, além das duas campanhas C e dos oráculos.
A auditoria abrange 73 modos independentes, dos quais 20 são os novos TRC.
O build final congelou **912 entradas**, reutilizou **127 objetos** e levou
**43,31 s**, mais **8,90 s** de configuração. São durações desta compilação
incremental, não comparação de builds idênticos nem vazão do simulador.
Os cinco artefatos protegidos e a DLL candidata mantêm os hashes anteriores;
as fontes completas congeladas permanecem locais.

MSM, DMA, demais periféricos, reset completo, catálogo/UI, segundo chip,
lifecycle/fila, licenças e os aceites de precisão física e vazão sustentada
continuam pendentes. TRC deixa a lista de funções ausentes, mas essa entrega
não encerra a etapa 9 nem o objetivo das etapas 0–11.

## Etapas 6/7/9: USART assíncrona própria no Core (21/12/2026)

O novo `st_usart` é um modelo C próprio de USART v1, sem dependência dos
registradores/periféricos do QEMU. Reutiliza o codificador de quadros de
`signal/uart`. Implementa palavras de 8/9 bits, paridade com 7/8 bits de
dados, OVER8/16, stops de 0,5/1/1,5/2 bits, preâmbulo idle de TX, TDR e shift
register separados, TXE/TC/RXNE, PE/FE/ORE e IRQ. Ler SR seguido de DR limpa
os erros; ler DR limpa RXNE; overrun preserva o dado anterior. O modelo
recusa mudanças de formato/BRR durante o quadro, admite abortar por UE=0
e preserva o quadro atual ao retirar TE. A referência de registradores e
transmissão é o [RM0090, USART](https://www.st.com/resource/en/reference_manual/rm0090-stm32f407-advanced-armbased-32bit-mcus-stmicroelectronics.pdf#page=974).

O tempo usa quatro ticks racionais por ciclo de **PCLK**, preservando fase
e progresso parcial ao retimar ou fechar o gate. Isso representa o centro
de um stop de meio bit mesmo com divisor BRR ímpar, sem arredondar cada bit
para ns. O tempo do UART não usa a duplicação de clock dos timers APB.
RX recebe somente snapshots aceitos do circuito, valida o start e amostra
os dados/paridade/stop no centro nominal. **Não implementa votação, ruído,
latência CDC ou equivalência em silício.** IDLE, break/LIN, wakeup, modo
síncrono, smartcard, IrDA, controle de fluxo, DMA e GTPR não foram aceitos.

O adaptador privado constrói os módulos assíncronos selecionados, valida
versão, faixa, gate, IRQ e rotas AF e publica seus níveis no GPIO. O perfil
`stm32f405-usart.xml` seleciona USART2, IRQ38, APB1 bit17 e os pads herdados.
A API adicional de RCC permite gates próprios de USART2/3 e TIM2..5;
o inicializador anterior continua restrito aos timers. As transações de
clock preparam cópias e só publicam o novo PCLK/gate/reset após confirmação
da CPU. O indicador interno RX_BUSY atende ao Scheduler, fora da janela
de registradores do guest. A DLL candidata e a ABI de CPU não mudaram.

**[M]** Três campanhas C passaram. A aceita executa **64.789 verificações**
da USART: 48 formatos, quatro padrões, buffer duplo, loopback de modelos,
erros PE/FE/ORE, falso start, ligação inicial baixa, aborto UE, gate/reset,
retiming e falhas transacionais. Inclui as suítes anteriores e o codificador
UART. Só restam os três warnings anteriores de RCC fixo/EXTI.

A campanha Core final passou **1.211 casos**: **1.130 regressões** e **81 novos**
(72 execuções de seis formatos em seis velocidades e duas origens, duas
paradas com transmissão em andamento, duas recusas de DMA, dois casos com
AF incorreto, duas recusas legadas e um IP). O firmware ARM conecta TX/PA2
a RX/PA3 por um fio real do circuito, atende IRQ38, registra três dados
na SRAM e retima APB1 de 16 para 4 MHz após a primeira recepção, mantendo
a CPU em 16 MHz. Não há injeção direta de bytes no receptor.

O oráculo independente constrói a geometria dos quadros com `Fraction`,
confere as bordas elétricas, os dados na SRAM/DR e as fronteiras RXNE/IRQ
durante a mudança de PCLK. Traces completos normalizados iguais em
**1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**. Tolerância elétrica de
**1 ns**, IRQ publicada até o próximo ciclo da CPU. Por exemplo, em 8N1,
os três RXNE esperados ficam em **22.032, 61.625 e 104.125 ns** relativos à
origem, com dados **85/166/255**. Os outros 73 modos independentes continuam
aprovados, totalizando 79 nesta auditoria.

O pacote `2026-12-21-arm-core-stm32-usart-{campaign.json,evidence.zip}` retém
**2.471 casos**, incluindo duas campanhas completas de 1.211 e as rodadas
intermediárias com falhas. A repetição final inclui a normalização do fim
do novo teste, preservando a versão anterior congelada. Primeiro,
o reset ainda usava a máscara exclusiva dos timers; depois, a consulta
interna RX_BUSY era recusada. Ambas as pontes foram corrigidas, e a rodada
de 15 casos passou antes da campanha completa. Duas invocações incorretas
do novo harness com o argumento `unsupported` foram retidas; o teste de
compatibilidade apropriado, de startup com clock, passou nas duas origens
com a DLL histórica sem essa capacidade. Há ainda três campanhas C no pacote.

O build aceito congelou **921 entradas**, reutilizou **138 objetos** e levou
**33,20 s**, mais **9,15 s** de configuração. São durações incrementais,
não benchmark de simulação ou prova de 3x sustentados. Os cinco artefatos
protegidos e a DLL candidata mantêm os hashes anteriores. As fontes completas
congeladas ficam locais; Git recebe fontes próprias e evidências/metadados.

A integração elétrica validada é de USART2 em um MCU. USART3 por descritor,
monitor UART/UI, múltiplos MCUs, modos especiais, DMA e aceite físico ainda
precisam de campanhas próprias. Também seguem abertos os demais periféricos,
MSM, reset completo, catálogo, segundo chip, lifecycle/fila, licenças e os
aceites globais de velocidades. A entrega não encerra as etapas 0–11.

## Etapas 5/7/9: duas USARTs por descritor em full duplex (21/12/2026)

O perfil `stm32f405-usart-pair.xml` acrescenta USART3 à seleção de USART2,
usando a IP v1 e o adaptador privado existentes. Os modelos C, o adaptador
de produção e a DLL candidata mantêm os mesmos hashes. A seleção traz
separadamente base MMIO, gate APB1 bit18, IRQ39 e rotas AF de USART3.

O firmware liga **USART2 TX/PA2 → USART3 RX/PB11** e
**USART3 TX/PB10 → USART2 RX/PA3** por dois fios elétricos. USART2 envia
três dados; a ISR de USART3 lê DR, registra SR/dado na SRAM e transmite a
resposta `dado XOR 0x5A`. A ISR de USART2 registra as respostas. Os dados
atravessam os pinos e os receptores dos dois periféricos. Após a primeira
recepção, APB1 muda de 16 para 4 MHz durante o tráfego, mantendo a CPU em
16 MHz. As duas IRQs são observadas e os dois contadores da SRAM chegam a 3.
Em 8N1, a ida contém **85/166/255** e a volta **15/252/165**.

Um ensaio direto do adaptador fecha somente o gate de USART3 entre
1.000 e 5.000 ns: seu fim de preâmbulo passa de **20.000 para 24.000 ns**,
enquanto o de USART2 permanece em **10.625 ns**. Resetar USART3 limpa seu
BRR e mantém o BRR e o prazo de USART2. A construção aceita as duas
instâncias e o backend entrega IRQ38/IRQ39 separadamente.

**[M]** Passaram **1.291 casos Core**: **1.211 regressões** e **80 novos**,
com 72 execuções full duplex (seis formatos, seis velocidades e duas origens),
duas paradas durante tráfego, dois casos com AF errado, duas recusas de
RX ambíguo e duas recusas legadas. O AF errado impede a recepção de USART3
e, por consequência, a resposta. Habilitar PB11 e PC11 simultaneamente como
RX de USART3 gera diagnóstico explícito. Na parada, os callbacks futuros
dos dois periféricos ficam inertes e os buffers são retirados.

O oráculo independente isola as duas direções físicas e usa a geometria
racional de quadros já validada para conferir bordas, DR, IRQs e SRAM de
cada receptor. Também confere a relação XOR e que cada resposta é escrita
depois da leitura correspondente. Os traces completos normalizados são
iguais em **1/1,5/2/2,5/3/Livre**, nas origens **0/1234 ns**. Mantêm-se
1 ns de tolerância elétrica e até um ciclo da CPU para publicar IRQ.
A auditoria agora cobre **85 modos**, incluindo seis novos full duplex.

O pacote `2026-12-21-arm-core-stm32-usart-pair-{campaign.json,evidence.zip}`
retém **1.307 casos**: 14 iniciais, 1.291 finais e duas recusas corretas com
a DLL histórica sem API de clock. A campanha C anterior é reutilizada;
seus arquivos C, cabeçalhos e CMake do motor permanecem com os mesmos hashes.
O build final congelou **926 entradas**, reutilizou **140 objetos** e levou
**2,67 s**, mais **9,14 s** de configuração. São durações incrementais de
build. Os cinco artefatos protegidos preservam seus hashes, e as fontes
completas congeladas ficam locais.

O ensaio cobre duas USARTs de **um MCU**, com RX central nominal. Múltiplos
MCUs, equivalência em silício, monitor UART/UI, modos especiais, DMA,
demais periféricos, MSM, reset completo, catálogo, segundo chip,
lifecycle/fila, licenças e os aceites globais de vazão/velocidades continuam
pendentes. A seleção por metadados avança as etapas 5/9; não encerra o
primeiro chip nem a etapa 11 de um segundo STM32.

## Etapas 4/8/10: memória compartilhada para futuros mestres DMA (21/12/2026)

`CheckedMemorySource` permite a um adaptador privado receber as regiões
da mesma imagem mapeada pela CPU. `CheckedMemoryBus` mantém os leases de
armazenamento e usa o motor de memória próprio para validar acessos diretos.
O bind é transacional; há leituras/escritas little-endian de 8/16/32 bits,
alinhamento, permissões da imagem e recusa de acesso por thread estrangeira.
As regiões não incluem MMIO. O barramento não usa acesso de debug para
contornar a permissão de uma ROM.

As escritas feitas pelo Core modificam o mesmo backing observado pela CPU.
Antes da escrita, o barramento reserva e registra os intervalos para
invalidação, incluindo todas as vistas virtuais dos mesmos bytes de host.
Intervalos adjacentes/sobrepostos podem ser reunidos. No próximo `beforeRun`,
o runtime retira a lista sob o mutex do componente, solta esse mutex e chama
a API nativa de invalidação **fora dos locks Core/componente**, antes de
executar guest. Uma falha impede a retomada. O runtime libera o barramento
depois que o encerramento nativo termina com sucesso; a memória continua
viva mesmo após a lista inicial da imagem ter sido descartada.

**[M]** O teste unitário cobre permissões, limites, alinhamento, endianness,
vistas compartilhadas e parcialmente sobrepostas, coalescência,
owner/thread, bind recusado sem efeito parcial e retirada dos leases.
O firmware ARM do teste de integração executa primeiro uma função na RAM
e seu alias somente de leitura, obtendo **1/1**. Um módulo privado de
conformidade altera a instrução pelo barramento do Core. A CPU volta a
executar as duas vistas e obtém **7/7**. Outro comando lê um dado escrito
pela CPU e escreve o destino, que a CPU lê como **0x11223344**. A tentativa
de escrever na flash é recusada e seu vetor inicial permanece intacto.

No controle negativo, o adaptador de teste omite deliberadamente a lista de
invalidações: as duas vistas ainda executam **1/1**, embora os bytes tenham
mudado. Isso confirma a sensibilidade do ensaio à execução de código antigo.
Esse controle existe somente no harness de conformidade. Os três comandos são
observadas nos tempos relativos **1.313, 2.125 e 2.438 ns**; os intervalos
de código têm dois bytes e os de dados quatro, para endereço primário e alias.

O ensaio de parada pausa com invalidações pendentes, fecha a CPU, libera os
leases e retoma os callbacks restantes sem nova escrita ou acesso ao backing.
O bind com região duplicada é recusado antes de iniciar a CPU nativa, sem
reter buffers. Também se verifica a liberação após a recusa de capacidade
de clock pela DLL histórica.

**Esta entrega é a ligação de memória necessária ao DMA, não um controlador
STM32 DMA.** O periférico de conformidade usa comandos privados via um
wrapper de GPIO. Os oito streams, FIFO, requisições de periféricos,
arbitragem e limites de acessibilidade do mestre DMA continuam pendentes.
Em particular, a permissão de CPU não prova que o DMA pode acessar CCM.
O RM0090 também exige tratar as restrições de
[DMA2 em memory-to-memory e de FIFO](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf#page=314).

**Validação desta entrega:** campanha inicial **9/9**, campanha completa
**1.322/1.322** e compatibilidade com a DLL histórica **2/2**. A campanha
completa congelou **932 entradas de fonte**, reutilizou **143 objetos** e
cobriu os seis fatores (1,00x a 3,00x e Livre) nas duas origens de tempo.
O pacote `2026-12-21-arm-core-peripheral-memory-campaign.json` e seu
`-evidence.zip`, em `engine/integration/qemu-static/results`, retêm
**1.333 casos** e a verificação independente dos **85 modos temporais**
anteriores. Os cinco artefatos protegidos e a DLL provedora permanecem
inalterados. A igualdade do tempo virtual entre fatores não demonstra
vazão sustentada de 3,00x no computador do usuário.

Esta fundação integra memória, execução e encerramento nas etapas 4/8/10.
Continuam abertas as demais entregas das etapas 0–11, incluindo o
controlador DMA real, periféricos restantes, encerramento das raízes
globais nativas, auditoria de licenças, integração de interface/catálogo,
segundo chip e medição de desempenho sustentado.

## Etapas 4/8/9/10: controlador DMA2 nominal de memória a memória (21/12/2026)

**[C]** `st_dma` é uma implementação própria dos registradores do DMA v2
descritos no RM0090. O perfil privado `stm32f405-dma.xml` seleciona DMA2,
gate/reset AHB1 bit 22 e as oito IRQs pelo descritor. O Core ganhou o tipo
de módulo DMA, mantendo os valores dos tipos anteriores. O modelo usa o
barramento compartilhado e seus leases; cada escrita enfileira invalidação
das vistas da memória antes da próxima execução nativa.

O modo implementado transfere flash/SRAM para SRAM sem requisição de
periférico. Cada um dos oito streams tem FIFO de 16 bytes, limiar de
1/4, 1/2, 3/4 ou cheio, packing little-endian de 8/16/32 bits, PINC,
MINC e PINCOS. O árbitro de cada porta usa PL e depois o menor número
de stream. NDTR é recarregado ao reabilitar; os endereços de programação
permanecem separados dos cursores internos. As flags HT/TC/TE, IRQ por
nível, limpeza W1C, parada com flush, gate e reset têm estado próprio.
O HT é gerado apenas ao cruzar a metade e não reaparece após W1C durante
a mesma transferência. Acesso negado gera TE e encerra somente o stream.

O modelo não permite saltar um deadline com uma operação de memória
retroativa. O Scheduler agenda cada beat como evento rígido. Clocks
racionais preservam a fase, inclusive durante gates. O plano de mudança
do RCC não escreve na memória; o estado candidato é publicado depois
da aceitação do clock nativo. Perfis anteriores continuam recusando bits
de DMA no RCC quando o dispositivo não foi selecionado.

**Tempo nominal, pendente de aceite físico:** um beat por porta e por
HCLK, alternando enchimento/esvaziamento em cada stream. Portas distintas
podem atender streams distintos no mesmo instante; o destino é processado
antes da origem. Não há ainda contenção com a CPU, wait states, CDC nem
prova de latência equivalente ao silício. HT é observado na metade dos
bytes entregues ao destino. Interromper um packing parcial faz flush da
largura de destino com preenchimento nominal zero dos bytes indefinidos.

**Limites restantes:** requisições de USART/SPI/ADC/timers, DMA1,
direct/circular/double buffer, bursts e arbitragem com a matriz completa
continuam pendentes. Configurações fora do modo suportado são recusadas.
A integração inicial limita os mestres DMA a SRAM e leitura da flash
declaradas no descritor, verificando os tamanhos contra o armazenamento.
CCM, aliases fora dessas janelas, ROM de sistema e MMIO não estão aceitos.
Essa restrição não representa todas as rotas de memória do chip físico.

Os ensaios adicionais encontraram e corrigiram uma falha na fundação da
entrega anterior: a leitura direta do barramento não verificava alinhamento,
embora a escrita verificasse. O wrapper agora recusa leitura desalinhada e
largura inválida antes de consultar a memória, preservando o valor de saída.
O teste unitário cobre explicitamente ambos os casos. A transferência DMA
desalinhada produz TE sem modificar o destino.

O firmware de conformidade também foi corrigido para não perder uma IRQ
entre consultar o contador e executar WFI: a consulta e a espera usam PRIMASK,
com retomada das interrupções em seguida. Esse erro era do harness; a campanha
que o revelou é retida como experimento não aceito. O ensaio focado posterior
passou **17/17**, incluindo as nove combinações PSIZE/MSIZE, falhas de leitura
em CCM/MMIO e por alinhamento, tentativa de escrita na flash, parada ativa e
recusa do modo de clock legado com retirada dos leases.

O oráculo independente usa o instante de EN, a fase de HCLK e a contagem
de beats de origem/destino para prever TC/TE; compara as IRQs efetivas, além
dos bytes e da execução de código pela CPU. Os testes C independentes passaram
em GCC com `-O0` e `-O2`: **924.007 verificações DMA** e **4.195 de RCC** por
otimização. A extensão de DMDIS descrita abaixo eleva o total DMA para
**924.020 verificações** por otimização. O DMA compila com `-Werror`; os avisos anteriores de indentação em
`st_rcc.c` permanecem registrados nos logs dessa compilação de RCC.

A revisão do campo DMDIS do RM0090 acrescentou o comportamento de hardware:
habilitar M2M **força FIFO ativo**, mesmo se o software deixar DMDIS em zero.
PFCTRL também é forçado a zero. Isso não implementa transferências em modo
direto. O teste de registradores do Core e a combinação PSIZE/MSIZE 16/16
bits exercitam a ativação automática. Os perfis sem DMA não anunciam a
capacidade de memória compartilhada; assim não recebem um mutex adicional
de drenagem a cada instrução da CPU.

A extensão de clock do firmware muda HCLK de 16 para 8 MHz por RCC enquanto
uma transferência está ativa. O oráculo integra os segmentos de frequência
com frações exatas, preservando a fase parcial e prevendo o instante da IRQ
depois da mudança. O fator de velocidade do hospedeiro permanece separado
dessa alteração de frequência pedida pelo firmware.

**[M] Fechamento da entrega:** campanha focada final **18/18**, campanha
completa **1.505/1.505** e recusa/limpeza com DLL histórica **2/2**. A versão
final congelou **940 entradas**, reutilizou **146 objetos**, configurou em
**9,18 s** e compilou em **19,74 s**. A primeira campanha completa anterior
à extensão de DMDIS/HCLK também passou **1.493/1.493** e permanece retida
como experimento anterior, sem substituir a validação das fontes finais.

O pacote `2026-12-21-arm-core-stm32-dma-campaign.json` e seu `-evidence.zip`,
em `engine/integration/qemu-static/results`, registram **1.525 casos aceitos**,
**14 modos DMA** conferidos independentemente e as provas dos **85 modos
temporais anteriores**. Cada modo DMA compara os seis fatores e as duas
origens; o modo de HCLK produz a primeira IRQ em **8.125 ns** depois da troca
16→8 MHz, conforme o oráculo. Os bytes, a ordem de IRQ e a execução das
duas vistas da RAM coincidem entre fatores. Isso valida tempo virtual e
estado, não a vazão sustentada de 3,00x no hospedeiro.

As fontes completas congeladas ficam nos arquivos locais indicados pelo
relatório; o Git recebe metadados, oráculos e logs, sem DLLs ou executáveis.
Os cinco artefatos protegidos e a DLL nativa permanecem inalterados.
O plano das etapas 0–11 continua em andamento nos itens ainda pendentes; a próxima
integração do DMA exige requisições reais de periféricos e seus cenários
de comunicação, além dos modos e critérios físicos listados acima.

## Etapas 5/7/8/9/10: USARTs por DMA1 e fios reais do Core (22/12/2026)

**[C]** O perfil privado `stm32f405-dma-usart.xml` seleciona DMA1 junto
ao DMA2 anterior e define as requisições de USART2/3 em registros DMA
compilados do descritor: RX2 stream5/channel4, TX2 stream6/channel4,
RX3 stream1/channel4 e TX3 stream3/channel4 ou stream4/channel7.
O adaptador valida streams/channels, colisões e controladores selecionados.
O acesso periférico fica restrito a DR da USART correspondente à rota,
separado do barramento de SRAM/flash; um PAR errado não ganha acesso
genérico a MMIO. DMA1 continua recusando memória a memória.

O modelo de USART publica DMAT/TXE e DMAR/RXNE separadamente e reproduz
os efeitos de DR nas transferências DMA de 8/16/32 bits. A recepção por
byte trunca a palavra de 9 bits; os tamanhos maiores a preservam. Erros
de recepção permanecem até a sequência SR/DR. A lógica de EIE foi corrigida
para exigir DMAR na comunicação multibuffer, mantendo RXNEIE/PEIE.
Perfis antigos sem rotas selecionadas continuam recusando DMAR/DMAT.

**[C]** O controlador implementa P2M/M2P com requisições por nível, modo
direto, FIFO, packing, circular e double buffer. O modo direto força MSIZE
igual a PSIZE e limpa PINCOS. Em circular, recarrega NDTR e os cursores;
em double buffer, força CIRC, alterna CT e permite alterar apenas o endereço
do alvo inativo. Escrever no alvo ativo gera TE e desabilita o stream.
Parar TX descarta o prefetch sem esperar outra requisição; parar RX faz
flush dos bytes recebidos. O esvaziamento de FIFO permanece habilitado até
se esvaziar e só grava uma palavra completa, salvo flush de parada.

Os avanços são cronológicos: primeiro o DMA atende os níveis anteriores
no HCLK aceito; depois os modelos USART avançam e publicam o novo snapshot
de requisições. Um novo nível pode ser atendido em um HCLK futuro, nunca
retroativamente no instante de publicação. Sem trabalho de memória ou
requisição pendente, o DMA não agenda polling de HCLK. Cada porta AHB tem
arbitragem própria; em P2M/M2P as duas portas podem atender o mesmo stream.
O M2M anterior mantém sua alternância de enchimento/esvaziamento.

**[M]** Os modelos independentes passaram em GCC `-O0` e `-O2`, com
**924.017 verificações M2M**, **278.567 de DMA periférico**, **64.812 de
USART** e **4.195 de RCC** por otimização. A matriz DMA cobre os dois
controladores, oito streams, larguras e thresholds, requests de canal
incorreto, gates, erros, parada e buffers. Os primeiros ensaios detectaram
um bloqueio ao baixar do threshold e uma gravação parcial prematura ao
empacotar bytes; ambos foram corrigidos e os relatórios falhos são retidos.

**[M]** O ensaio focado do Core passou **12/12**. O firmware programa quatro
streams DMA, cruza PA2→PB11 e PB10→PA3 em full duplex e recebe oito palavras
por direção. Não lê nem escreve DR pela CPU. Cobre direto, FIFO com memória
de 32 bits e USART de 8 bits, palavras de 9 bits com BRR ímpar, rota TX3
alternativa, circular e double buffer em TX/RX. As IRQs de conclusão do
DMA TX antecedem o último bit serial; o firmware espera o TC da USART.
Canal incorreto deixa a transferência aguardando; PAR fora de DR gera TE
sem transmitir os dados. A parada com streams ativos torna inertes os
callbacks restantes e retira os leases.

O oráculo independente deriva as bordas elétricas a partir de UE, BRR,
formato e fase racional de PCLK, e calcula as IRQs DMA pelos grants HCLK
e pelos instantes de RXNE/TXE. Verifica as formas de onda completas, os
bytes recebidos e cada IRQ, além da igualdade entre fatores e origens.
Não usa o encoder C do produto para produzir os valores esperados.

**Limites:** tempo de arbitragem/handshake nominal, uma amostra central
de RX, sem contenção de CPU/wait states, ruído/CDC ou equivalência de
latências em silício. Bursts, flow controller periférico e requisições
de SPI/ADC/timers e demais IPs continuam pendentes. Circular/double buffer
estão exercitados nesta integração USART; isso não conclui seu aceite em
todas as cargas. A seleção dos fatores não demonstra vazão sustentada.
Referência funcional: [RM0090, DMA e comunicação USART por DMA](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf).

**[M] Fechamento:** campanha completa **1.616/1.616**, focada **12/12** e
compatibilidade/limpeza com DLL histórica **2/2**. A campanha final congelou
**945 entradas**, reutilizou **146 objetos** e compilou em **18,24 s**.
O pacote `2026-12-22-arm-core-usart-dma-campaign.json` e seu `-evidence.zip`,
em `engine/integration/qemu-static/results`, retêm **1.630 casos aceitos**,
os oito cenários USART/DMA nos seis fatores e duas origens, as provas dos
**14 modos M2M** e dos **85 modos temporais anteriores**, além dos ensaios
falhos de desenvolvimento. A DLL provedora e os cinco artefatos protegidos
permanecem inalterados; o Git recebe apenas fontes próprias e evidência
textual compactada, sem novos executáveis/DLLs. O plano completo das etapas
permanece em andamento, incluindo os limites acima, outros periféricos,
ciclo de vida global, licenças, interface/catálogo e segundo chip.
