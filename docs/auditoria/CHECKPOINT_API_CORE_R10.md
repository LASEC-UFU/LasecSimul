# Capacidade de checkpoint na sessão do Core

O checkpoint experimental agora tem uma tabela opcional de CPU e métodos em
`CheckedCpuSession`. Clientes reais dessa classe, compilados por GCC e MSVC,
consultam, abrem, abortam e confirmam a transação pela DLL. Não usam variáveis
de ambiente para acionar hooks. Passaram **54 processos**.

O provedor ensaiado continua privado. A instalação atual e os grants do
Scheduler permanecem anteriores; esta etapa ainda não reserva solver,
entradas externas, FPGA/CLP, áudio ou observadores. A meta integral segue ativa.

## Contrato opcional e ABI

`engine/cpu/include/lqemu/cpu_checkpoint.h` define a capacidade v1:

- `query`: geração atual, estado ativo/passivo, token e contadores; origem
  aceita e relógio próprio real, que é especulativo durante a reserva.
- `begin`: exige geração correspondente, opt-in experimental explícito,
  tamanho de request, campos reservados zerados e limite de memória.
- `resolve`: exige geração/token, escolhe aborto ou confirmação e devolve o
  estado resultante. Token incorreto/consumido e requests inválidos recusam.

O estado ativo informa o orçamento máximo desde `start_cycles`, deadline
nativo e bloqueio por MMIO. A amostra própria vem da nova consulta privada
validada na unidade dona do relógio, não de tempo reconstruído pelo hook.
A flag `IRQ_LINE` informa o bit HARD nativo amostrado; não é ID de vetor nem
garantia de serviço de qualquer IRQ mascarada.

Confirmar publica o tempo e despacha os timers vencidos antes de devolver.
O cliente verifica a linha de IRQ na resposta da confirmação, antes de
executar a próxima unidade guest. Abortos conservam o pedido concorrente de
saída e restauram CPU/backing/tempo; contadores de trabalho executado não
retrocedem. Recusas preservam outputs e mantêm uma reserva já ativa.

Layouts v1 x64 conferidos estaticamente pelos dois compiladores: config 32,
resolução 32, estado 144 e tabela 40 bytes. O layout de estado é fixo por
versão; `struct_size` não autoriza escrever uma estrutura maior no caller v1.
A tabela tem versão/tamanho/flags/reservado e três ponteiros obrigatórios.

O novo lookup é exportado somente pela definição experimental
`arm_checked_checkpoint.def`: **205 exports**, com os **204 ordinais
anteriores preservados**, e `lq_cpu_checkpoint_api` no ordinal 205. O teste
inspeciona a PE e compara nomes/ordinais e imports com a base. A tabela
checked v2 não mudou. Não foi feita nova certificação de distribuição.

O dispatcher usa `arm_checkpoint_owner.h`, uma declaração mínima de
propriedade, sem importar layouts de controladores/clock. A ponte da instância
e a tabela do engine ficam em `arm_checkpoint_api.inc` e
`arm_checkpoint_engine.inc`, compostas nas unidades donas. A lookup opcional
é para `tcg-arm`; o perfil implementado continua M4F exclusivo/racional,
com as restrições da [janela SysTick](ACTIVE_SYSTICK_CHECKPOINT_R10.md).

## Integração no Core

`CheckedCpuSession` oferece `supportsCheckpoint`, `checkpoint`,
`beginCheckpoint` e `resolveCheckpoint`. Carrega e valida a tabela antes de
criar a CPU. Ausência é suportada: métodos retornam `-ENOTSUP`, sem alterar
o output. A disponibilidade da tabela não certifica todos os modos/modelos;
o provedor ainda pode recusar um perfil ou operação não suportados.

Os métodos aplicam a regra de thread dona e só publicam a cópia local do
resultado em caso de sucesso. Fechar uma CPU com reserva viva devolve Busy;
o handle, callbacks e backing continuam retidos. O chamador precisa resolver
na thread dona antes de fechar. O fixture conclui o close retryable normal,
incluindo a drenagem RCU, em vez de presumir sucesso na primeira chamada.

Os includes Windows de Session/Service receberam guard para `NOMINMAX`:
o GCC do SDK já define a macro, e a redefinição anterior impedia este build
com Werror. Isso não altera o comportamento de serviço. Seu runtime não
ganhou checkpoint nesta etapa.

## Campanha executada

**18 processos Core:** três frequências (12/16/168 MHz), dois compiladores
e três modos (referência de uma unidade, aborto/repetição e confirmação).
Firmware próprio e SysTick ativo; começa no ciclo 14, admite 123 unidades
até o ciclo 137 e termina em 714, com cinco execuções do handler.

Para cada frequência, os seis resultados coincidem: os 16 registradores,
instante/fase/denominador e os **128 KiB completos byte a byte**. Não se
comparam apenas hashes/folds. As RAMs binárias ficam privadas; seus SHA256
estão no relatório. A origem aceita e o próprio real são comparados pela
interface pública, incluindo frações em 12/168 MHz.

Os processos também verificam requests curtos, opt-in ausente, geração
inválida, reservado inválido e memória insuficiente; token/geração incorretos,
commit fora do domínio booleano e resolução duplicada; reserva duplicada e
close enquanto ativo; thread estrangeira; reentrada de query no callback
MMIO; geração nova após reset e recusa da configuração antiga. Todos os
outputs amostrados nas recusas permanecem intactos. A thread estrangeira
também envia um `requestExit` real, conservado pela resolução.

**Dois processos sem a capacidade:** os mesmos wrappers GCC/MSVC carregam a
DLL base de 204 exports; detectam ausência e preservam outputs com ENOTSUP.

**Dez rejeições de tabela:** cinco variantes nativas, em cada compilador,
alteram versão, tamanho, flags, reservado ou função obrigatória. O Core
recusa antes de criar a CPU. São ensaios do loader, não sessões guest nem
prova de unload das raízes nativas carregadas pelo módulo.

**24 regressões nativas:** nove de SysTick, 12 do checkpoint agregado e
três de load no presente, com os executáveis anteriores e a DLL nova.
Somando 18 + 2 + 10 + 24: **54 processos**. Os positivos que ativam a CPU
completam sua drenagem/retirada normal; nenhuma evidência foi contada como
benchmark de throughput ou reinício completo do runtime.

## Build e rastreabilidade

`test_checkpoint_core_api.py` recebe `--native`, `--active`, `--vs` e
`--output` novo. Reconstrói relógio, instância e engine, reutilizando 719
objetos por hash. Cada variante de tabela recompila somente o engine.
Compila Session, Service e o cliente standalone em GCC e MSVC x64; não
recompila o Core inteiro, Scheduler, editor ou os 722 objetos nativos.

O cliente GCC usa Werror com exceções explícitas para cast de GetProcAddress
e indentação do código legado; MSVC usa `/W4 /WX`. Os compiladores são
executados sequencialmente. As identidades dos fontes atuais, PE, relatórios
antecessores e novos fechamentos são conferidas; a base/SDK são verificados
antes/depois. Os objetos/fontes gerados antecessores permanecem imutáveis,
sem presumir que os inputs canônicos antigos ainda sejam os do checkout.

Evidência: [manifesto](execucao/r10-checkpoint-core-api/manifesto.json) e
[ZIP com 82 entradas textuais](execucao/r10-checkpoint-core-api/evidencia-texto.zip).
SHA256:
`f1e612cb3f30bbfe8ac6a87f51fb3a08cef42e7f63b8281d476f414083600e1d`.
Publicados fontes próprios, comandos, fechamentos, metadados PE e logs
funcionais. Não são publicados binários, SDK, RAM binária, stdout de
compilação, ambiente completo do MSVC ou telemetria do PC.

Os hooks privados anteriores continuam compilados para os replays das
regressões. Os 18 processos Core acionam somente a nova API. Isso não é
aprovação para distribuir esses hooks ou instalar essa DLL como produto.

## Próximo gate

O Scheduler ainda precisa reservar produtores/observadores e tratar entrada
descoberta dentro do lote, MMIO parcial, cancelamento e rejeição da reserva.
Não deve publicar `.own`, registradores ou RAM especulativos como estado
aceito. A capacidade opcional sozinha não autoriza aumentar grants.

Serviço/coortes, outras ISAs/modelos, DWT ativo, timers Core, DMA, WFI
reservado, sete plataformas/fidelidade, lifecycle terminal, IRQ100k/
velocidades globais, soak/RSS e SDK/fontes/notices/CI/distribuição continuam
abertos. Nenhum ganho novo de velocidade foi medido.
