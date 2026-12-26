# Cancelamento cooperativo com o Core ocupado

O probe agora pode receber um pedido de cancelamento por um ticket atômico,
sem chamar código nativo a partir do produtor. Isso cobre notificações que
podem ocorrer com o mutex do Core já adquirido: comandos, dirty, pausa,
artefatos, teto e alterações internas da fila. **Passaram 138 processos**.

O ticket complementa a interrupção ativa anterior de eventos/timers. O
runner precisa limitar cada chamada nativa e consultar o ticket entre elas.
A aplicação ainda não executa probes automaticamente nem aceita lotes
maiores; o replay aceito desses testes continua em uma instrução por callback.

## Contrato

`Scheduler::speculationPoll(token)` exige a thread dona de uma barreira
ativa e devolve um `SpeculationPoll`. Cópias do ticket podem ser lidas em
qualquer thread. `cancelled()` lê somente o indicador atômico, sem acessar
Scheduler, memória da CPU ou callbacks. O ticket vazio já está cancelado.

O indicador é publicado apenas quando solicitado. Alterações da fila,
notificações de trabalho e mudanças de teto o marcam; a publicação não
chama o callback de interrupção nem espera pela thread dona. A referência
compartilhada atômica protege a vida do indicador, sem reter o Scheduler ou
uma sessão nativa. Essa publicação pode usar sincronização interna da
biblioteca C++; não é uma promessa de operação wait-free. A leitura rápida
do ticket não precisa obter o mutex do Core.

A criação confere também as gerações e condições da fronteira, cobrindo
trabalho que chegou antes da publicação tardia do ticket. O mesmo ticket
nunca volta a false. Uma tentativa de rollback o cancela e retira sua
publicação antes de restaurar CPU/RAM. Se a restauração falhar, ele continua
cancelado e não pode ser reemitido naquele token. A dona precisa concluir
o tratamento do erro. Um token novo pode criar outro indicador limpo.

O ticket permanece seguro e cancelado depois de destruir o Scheduler.
Um resultado false não reserva produtores/leitores, não substitui a
consulta da fronteira e não autoriza publicar estado futuro.

## Teste nativo com produtores sob o mutex

O perfil com SysTick desabilitado mantém o orçamento privado máximo de
64 milhões de instruções nominais. O runner usa blocos de **1.024** e
consulta o ticket antes do próximo bloco. Outra thread adquire o mutex
do Core, emite uma das seis fontes abaixo e exige o ticket cancelado ainda
dentro dessa seção. Só depois enfileira as entradas causais de IRQ/RAM.

- notificação de comando;
- `markDirty`, exercitando sua fila pendente;
- pausa seguida de retomada;
- notificação de artefato;
- notificação de mudança do teto;
- inserção de evento pelo caminho unlocked.

Esses casos verificam os pontos de notificação; não certificam a execução
da fila completa de comandos ou de todos os modelos de `SimulationSession`.
O produtor não instala nem chama o solicitador nativo nesses probes.

Foram **36 probes**: seis fontes × três frequências × GCC/MSVC. Com mais
seis referências, são 42 processos. Todos pararam antes do orçamento,
executando entre 276.480 e 4.517.888 instruções privadas. O progresso
observado depois da leitura do contador pelo produtor ficou entre zero e
1.024 instruções. Esse é um resultado desta campanha; não é garantia de
latência de parede ou benchmark de throughput.

Após descartar o trabalho privado, os traces de 393 registros ficaram
idênticos byte a byte à referência, incluindo registradores, relógio/fase,
IRQ, MMIO e snapshots completos de RAM. O firmware consumiu a entrada de
RAM. As referências também coincidem com o perfil de preempção ativa.

## Coordenação e falhas

Dois processos adicionais executam 11 cenários por compilador: as sete
fontes de notificação/alteração interna, publicação tardia, vida após
destruição, falha/repetição de rollback e tarefa do owner. Verificam
token/thread incorretos, captura de entrada anterior à emissão do ticket,
ausência de chamadas nativas sob o mutex, cancelamento persistente e token
novo limpo após reset.

O controle negativo que retira a publicação do indicador causa falha antes
de qualquer replay. A primeira campanha detectou a falha, mas a exceção da
thread produtora terminava o processo de forma anormal. O fixture agora
captura essa exceção, faz join e a entrega à thread principal, produzindo
o código de falha esperado. A versão aceita é `campaign-v2`, na raiz de
`%TEMP%/lqemu-speculation-poll-current.txt`.

| Grupo | Processos |
|---|---:|
| Fronteira, 16 cenários por compilador | 2 |
| Retenção do owner | 2 |
| Interrupção ativa | 2 |
| Ticket cooperativo, 11 cenários por compilador | 2 |
| Entradas causais anteriores | 18 |
| Perfil nativo de interrupção ativa | 12 |
| Perfil nativo cooperativo | 42 |
| Barreira de rollback anterior | 54 |
| Mutantes detectados | 4 |

Os quatro mutantes retiram validações de fila/notificação, a chamada de
interrupção ou a publicação cooperativa. São falhas esperadas incluídas
nos 138, não casos positivos adicionais.

## Build e evidência

A campanha aceita recompilou nove unidades por compilador para usar o
layout atual de Scheduler. Um compilador por vez, sem rebuild nativo,
promoção de DLL ou rebuild da aplicação inteira. O runner permanece:

```text
python -B engine/integration/qemu-static/test_speculation_frontier.py \
  --native <relatorio-sdk> --checkpoint <relatorio-checkpoint-core> \
  --fence <relatorio-barreira> --causal <relatorio-entradas-causais> \
  --vs <Visual-Studio-BuildTools> --output <nova-campanha>
```

O [manifesto público](execucao/r10-speculation-poll/manifesto.json) acompanha
**160 entradas textuais**, com fontes próprios, logs, relatório e seis traces
decodificados. SHA-256 do ZIP:

```text
d5f46287d6be3ac7b15d851dc84cfc517920c30264468e34fc7993acbfee517d
```

Binários, corpos do SDK, stdout de compiladores e telemetria do PC ficam
fora do ZIP. O logger do computador foi preservado.

## Pendências da meta

O cancelamento ainda depende da publicação de notificações pelos produtores
reais. Escritores diretos de RAM e leitores de estado futuro precisam
participar de um protocolo de reserva. Faltam aceitação atômica, integração
de lotes maiores e ganho medido no produto. IRQ100k, sete plataformas e
fidelidade, lifecycle, velocidades/soak globais de MCU/FPGA/CLP/áudio/gráficos
e SDK/fontes/notices/CI/distribuição continuam abertos. A meta integral da
auditoria permanece ativa.
