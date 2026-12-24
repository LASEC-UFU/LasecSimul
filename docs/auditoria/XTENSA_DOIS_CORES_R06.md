# Dois núcleos Xtensa retidos e RAM coerente — R01/R04/R06

O serviço experimental `tcg-xtensa` agora admite um ou dois núcleos do mesmo
modelo/frequência, em LX6 ou LX7. O bootstrap cria os grafos 0/1, com PRID
distintos, na mesma thread proprietária. Cada slot tem geração, handle,
mapas, callbacks e contador de sessão independentes. Fechar o firmware de
um slot conserva o outro executável; o slot fechado pode receber outro
firmware antes do encerramento do vizinho.

Isso é execução determinística intercalada, não duas threads host executando
TCG em paralelo. O runtime nativo continua com boot único e fechamento final
terminal; ativação fixa a DLL. Misturar LX6/LX7 ou frequências diferentes é
recusado antes de criar os grafos. Não se aprova aqui uma placa ESP32 completa.

## RAM compartilhada e invalidação de código

No perfil privado `LQEMU_TCG_SHARED_MAP_EXPERIMENT`, mapas com o mesmo host
e tamanho integral compartilham um único RAMBlock nativo. Cada mapa possui
seu próprio MemoryRegion RAM terminante e proprietário QOM; um objeto
separado possui o RAMBlock. O mapa conserva uma referência a esse backing
até sua finalização. Só o backing executa o destrutor nativo do RAMBlock.

Uma região alias nativa seria achatada no target durante a criação do
FlatView, perdendo a retenção específica do mapa. A vista RAM mantém essa
identidade para históricos/pins, enquanto o mesmo ram_addr conserva os
mecanismos TCG de dirty-code e invalidação entre núcleos. Finalização do
mapa solta o backing antes de enfileirar seu recibo RCU posterior. Assim,
o último mapa também cobre a retirada do RAMBlock; os outros não precisam
esperar pelo fim de todos os firmwares que usam o mesmo armazenamento.

A vista copia apenas os campos RAM/terminação/ram_block equivalentes ao
inicializador nativo, preservando o destrutor vazio; o backing usa o
`memory_region_init_ram_ptr` original. Essa dependência do layout nativo
pertence à receita privada, não à ABI do Core. A lista de backings não
possui uma referência extra e é acessada/finalizada sob BQL.

Permissões continuam por mapa. Sobreposição parcial com qualquer escrita
continua recusada; não há heurística de unir intervalos diferentes. Builds
sem esse opt-in conservam a recusa anterior de aliases graváveis. O Core
precisa manter o armazenamento estável em todos os mapas que o utilizam.

O teste aquece um TB no core 1 (`movi a2,77; j início`); o core 0 escreve a
instrução de valor 88 por outro endereço guest do mesmo backing. O core 1
volta ao início e obtém 88, sem reset, debug-write ou invalidate explícito.
Também se verifica o PC: a primeira fixture alterava indevidamente um byte
do salto de 24 bits, foi rejeitada e corrigida pela desmontagem.

O controle `--separate-shared-control` admite os mesmos endereços host mas
aloca RAMBlocks independentes. Ele termina precisamente com
`SHARED CODE STALE actual=77 expected=88`; uma falha genérica ou timeout não
conta como controle detectado. O controle não é um provedor aprovado.

## Fronteiras de tempo e fechamento

Run respeita a fronteira nativa de pares e informa RUN_SERVICE/FRONTIER
quando não há grant. Publicação de tempo concluído conserva o limite do
núcleo ativo mais lento. WAITI/idle usa a transação racional retida, com
deadline nativo e sem ultrapassar pares ativos. Clock/idle são consultáveis
por slot; frequência permanece fixa e set_hz/save/load retornam ENOTSUP.

Begin exige todos os slots sem sessão e processa explicitamente trabalho
AS/TLB que o fechamento de um mapa pode deixar no vizinho já parado.
Sample permanece somente leitura e pode recusar trabalho pendente. A retirada
terminal primeiro fecha os espaços dos dois grafos, depois para o dono e
libera CPUs/mapas/grafos por seus recibos. Não para o dono após apenas o
primeiro espaço fechado.

## Evidência e limites

O ensaio `test_xtensa_dual.py` passou em 16 processos GCC/MSVC: LX6/LX7,
entradas par/ímpar e dono principal/worker, com quatro pares de épocas por
processo. Ambos os núcleos ficam residentes/runnable e recebem grants
alternados. O incremento simples compartilhado é propositalmente não
atômico: ambos leem antes de escrever, produzindo uma atualização perdida,
sem inventar atomicidade. PRID, RAM, TB, fechamento independente, buffer
privado liberado, buffer compartilhado retido e rebind limpo são conferidos.
Quatro controles de RAMBlocks separados detectam o TB obsoleto.

A campanha do circuito passou em 24 cenários: dois chips × seis fatores ×
duas origens. Cada cenário executa três pares de épocas, com IRAM/DRAM
compartilhadas, WAITI/CCOMPARE, GPIO de laboratório, fonte de 3,3 V e cargas
resistivas no solver real. São 72 pares/144 execuções de firmware. Fechar o
core 0 conserva os leases comuns; fechar o core 1 retira o último vínculo.

O oráculo considera o rejoin individual: o núcleo que efetuou idle conserva
o primeiro limite do seu ciclo após o deadline; o vizinho acordado pode
alcançar o deadline nativo inteiro com fase zero. Em LX7, na segunda época,
isso produz ecos em 8.438 e 8.437 ns no ensaio com origem zero. A expectativa
inicial que atribuía a mesma fase aos dois foi rejeitada. Não se ajustou o
backend para tornar esses eventos artificialmente simultâneos.

Repetiram-se 2.112 épocas de serviço com um núcleo em GCC/MSVC (incluindo
duas sequências de 1.000), 16 sessões exclusivas, os 24 circuitos exclusivos,
os 24 circuitos de serviço com um
core/três épocas e os 280 processos AVR/F411/áudio/IPC. O build novo
preservou as referências e reutilizou 79/80 objetos comuns por hash.
As regressões de sessão e primitivas nativas estão discriminadas no
[manifesto](execucao/r06-xtensa-dois-cores/manifesto.json).
Não confundir os ensaios próprios com boot ESP-IDF ou IP GPIO Espressif.

Continuam abertos: IPC/IRQ intercore e MMU/cache/Flash/boot do SoC real,
aplicações ESP-IDF, rollback parcial, unload/restart nativo, bancada física,
soak/RSS, distribuição e capacidade sustentada/IRQ100k. O mapa ARM antigo
não foi migrado. Os demais chips e todos os gates globais da auditoria
permanecem no objetivo integral.
