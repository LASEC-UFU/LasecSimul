# Geradores QAPI/trace no replay ARM

Continuação: a [receita v5](GERADORES_AUXILIARES_R02.md) acrescenta 20 saídas
auxiliares regeneradas. Os números e resultados abaixo registram a
campanha v4, preservada como referência histórica.

A receita nativa v4 substitui 604 templates prontos de QAPI/trace pela
execução dos geradores e schemas correspondentes. Preserva as 722 unidades,
archives, conjunto explícito, link e requisitos GCC do
[perfil ARM congelado](PERFIL_LINK_ARM_R02.md). Não é uma reconstrução do
provedor ARM atual a partir de um checkout limpo nem aceite dos outros perfis.

O pacote passa de 2.099 para 1.658 templates: retira 604 saídas e acrescenta
163 entradas de geração. QAPI produz também 43 arquivos `.trace-events`
consumidos pela etapa de trace; esses arquivos intermediários são gerados,
não copiados do scratchpad. São 259 comandos em ordem explícita: um QAPI
seguido dos 258 comandos de trace. As 604 saídas necessárias são comparadas
por bytes normalizados somente quanto aos tokens de relocação já existentes
na receita; a comparação não ignora alterações de conteúdo ou de newline.

## Executor e pré-verificação

Cada gerador roda em um processo Python com `-I -S -B`: sem user site,
variáveis Python de ambiente ou gravação de bytecode. O executor fixa os
separadores POSIX de `os.path.relpath`, usados pelo Python MSYS da referência,
para reproduzir os nomes de `trace-events` embutidos nos headers. Não modifica
o código dos geradores de terceiros. Sem essa adaptação, 119 headers
divergiram; com ela, as 604 saídas coincidiram com a referência.

O registro de hashes ocorre após descarregar os streams de saída de trace,
que permanecem vivos no módulo até o encerramento. A primeira tentativa
registrou hashes de arquivos ainda bufferizados e foi rejeitada; o pacote
anterior e os seus metadados ficaram preservados.

O executor audita aberturas de arquivos Python: leituras ficam nos fontes
materializados ou no prefixo do Python, e escritas nos diretórios de saída
QAPI/trace. Recusa criação de subprocessos e sockets pelos geradores. A
receita vincula 75 arquivos observados do runtime Python e o executável;
isso não constitui inventário completo das DLLs transitivas do Python ou
uma barreira de segurança para código host adversarial. Os módulos
frozen/builtin são registrados, e a closure de chamadas de sistema continua
não demonstrada.

O replay carrega seu módulo próprio diretamente dos bytes Python verificados
por hash, sem consumir/criar cache de bytecode no pacote. Os arquivos e o
conjunto de caminhos do pacote de entrada permaneceram iguais nos testes.
Os templates das saídas geradas ficam ausentes da tabela de entradas; sua
reintrodução deliberada é recusada pela validação semântica.

## Controles e build

Passaram 12 observações: geração relocada em caminhos com espaços, cache de
bytecode inválido ignorado, recusa de `-O`/jobs 0 ou 3, entrada/plan alterados,
snapshot reintroduzido, saída deliberadamente divergente e três probes de
leitura/escrita/subprocesso. O driver próprio incorreto teve seu hash
atualizado no controle; ainda assim, a comparação independente com as saídas
congeladas o recusou antes do scan/compilação C/C++.

O modo `generate` agora termina antes de consultar ferramentas GCC. A
tentativa anterior fazia consultas `-print-prog-name` apesar de registrar
`compilerInvoked=false`; foi interrompida com zero objetos compilados. A
receita corrigida foi preparada e testada novamente, com saídas novas.

A reconstrução final usou a cópia relocada do pacote, um novo diretório de
fontes com espaços e o SDK copiado vinculado. Regenerou as 604 saídas e
compilou as 722 unidades, sem reutilizar objetos nativos. As 2.161
dependências e o grafo de comandos C/C++ coincidiram com a referência,
considerando apenas os tokens de relocação. Todos os 2.099 templates da
receita anterior foram reproduzidos no diretório novo, incluindo as saídas
agora geradas. Nenhum provedor aceito foi substituído. Houve no máximo dois
jobs; testes nativos permanecem sequenciais.

O corpus funcional congelado passou em 147 processos: 20 clientes GCC/MSVC,
12 Scheduler, 48 Arduino e 67 HAL. Os traces observáveis coincidiram com a
referência, preservando 203 exports, imports e o objeto de recurso Windows.
Foram 143 traces brutos iguais; os quatro restantes usam somente a
normalização do contador diagnóstico de polling/retry já delimitada.
Os clientes/Core são os binários previamente vinculados por hash; não houve
reconstrução do Core atual. Dezesseis observações adicionais confirmaram a
variação desse contador; oito controles do normalizador recusaram mudanças
em dados, ABI e registros de cleanup, sem ignorar dados guest ou saída
funcional.

O [manifesto](execucao/r02-native-generators/manifesto.json) e o
[pacote textual](execucao/r02-native-generators/evidencia-texto.zip)
preservam 1.933 entradas: comandos, auditoria Python, hashes, fontes próprios,
relatórios e logs funcionais. As tentativas anteriores e o cancelamento
antes de compilar também estão identificados. Corpos de SDK/terceiros,
executáveis, objetos, imagens e telemetria privada do PC ficam excluídos.
A candidata não substitui os marcadores de provedores aceitos anteriores.

## Reprodução e limites

```text
python engine/integration/qemu-static/native_generators.py --packet <pacote-v3> --sdk-root <SDK-vinculado> --output <pacote-v4-novo>
python engine/integration/qemu-static/test_native_generators.py --packet <pacote-v4> --sdk-root <SDK-vinculado> --output <testes-novos>
python <pacote-v4>/replay.py build --packet <pacote-v4> --sdk-root <SDK-vinculado> --output <build-novo> --jobs 2
```

A preparação ainda lê o diretório de geradores original para constituir o
pacote privado. O replay posterior usa as cópias declaradas, sem o venv
original; o audit Python e o scan de dependências delimitam as provas, sem
afirmar rastreamento completo de todos os acessos Win32 do toolchain/provedor.

Permanecem 38 entradas congeladas de `out-module`, incluindo configurações,
decodificadores, tabelas e metadados. Faltam provisionamento completo,
fontes/notices de SDK/Python, disponibilidade do pacote em checkout/CI limpos,
revisão de licenças e demais variantes. Não são 604 bibliotecas reescritas
ou obrigações GPL removidas. Hardware/ISA/corpus completos, lifecycle,
fidelidade física, soak/RSS, IRQ100k em tempo real e velocidades globais
FPGA/CLP/áudio/gráficos continuam abertos. A meta integral permanece ativa.
