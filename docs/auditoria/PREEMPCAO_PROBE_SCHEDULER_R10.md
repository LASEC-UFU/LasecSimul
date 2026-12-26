# Interrupção opcional do probe por produtores da fila

O Scheduler agora pode solicitar a interrupção de um probe privado quando
outra thread insere um evento ou altera um timer pelos métodos públicos.
A solicitação ocorre fora do mutex do Core, no máximo uma vez por barreira.
A restauração desarma essa via e espera chamadas em andamento terminarem
antes de tocar o estado nativo. **Passaram 93 processos**.

Isto reduz trabalho privado que precisaria ser descartado. Ainda não aceita
lotes maiores, não ativa especulação automaticamente no produto e não
demonstra throughput IRQ100k ou velocidades globais de 1,00× a 3,00×/Livre.

## Contrato e vida das chamadas

`guardSpeculation(rollback, interrupt)` recebe um segundo callback opcional.
Os métodos públicos `scheduleAt`, `scheduleEvent` e `setTimer` o acionam
depois de liberar o mutex do Core, se o produtor for outra thread. Timer
com versão obsoleta é ignorado; cancelamento aceito de timer também pode
interromper. A thread dona não interrompe a si própria.

O callback deve usar somente operações thread-safe de cancelamento ou
metadados, manter suas capturas válidas e nunca esperar pela thread dona.
Uma marca atômica evita chamadas duplicadas, inclusive quando o callback
enfileira trabalho de forma reentrante. Exceções ficam registradas como
falha na fronteira; não desfazem a entrada já enfileirada nem escapam pela
chamada do produtor.

Ao restaurar, o Scheduler retira o registro da publicação, libera o mutex
do Core e espera o empréstimo do callback terminar. Só depois executa o
rollback nativo. Um produtor que já copiou o registro precisa conferir se
ele ainda está ativo sob o lock desse registro. Assim o registro não pode
continuar chamando uma sessão depois de a dona terminar a restauração.

`CheckedCpuSession::makeExitRequester()` cria um solicitador com referência
fraca ao estado interno. Ele pode ser criado antes de `start`, retorna false
antes da criação da CPU, depois de `close` e após destruir o wrapper. Não
mantém uma CPU viva nem cria outra sessão. A chamada serializa com `close`
pelo lock de requests existente; a destruição revoga solicitações antes da
limpeza, inclusive se o estado precisar ser colocado em quarentena.
Isso não resolve o singleton ou unload/restart do runtime nativo.

## Cobertura de produtores nesta etapa

A interrupção ativa está ligada aos métodos públicos de eventos e timers.
Inserções unlocked, dirty, comandos, artefatos, pausa/teto e outros caminhos
continuam exigindo a consulta limitada da fronteira e seus mecanismos
anteriores de cancelamento. Esta etapa não transforma todas essas fontes
em produtores reservados e não certifica Stop completo da aplicação.

O produtor pode chegar antes de uma abertura terminar ou depois de o probe
naturalmente parar. O protocolo tolera solicitação conservadora ou registro
já desarmado; um resultado de fronteira sem alterações continua sem ser
uma autorização de aceitação atômica. Leitores/escritores externos de RAM
também continuam fora da reserva integral.

## Experimento nativo

O cliente causal ganhou um perfil com SysTick desabilitado para permitir
um orçamento privado de **64.000.000 instruções nominais**. Outra thread
enfileira IRQ, escrita de RAM consumida pelo firmware e observador quiet,
depois de o cliente iniciar a chamada longa. A primeira inserção chama o
solicitador fraco. O teste exige:

- solicitação com o marcador da chamada nativa ativo;
- trabalho privado maior que zero e menor que o orçamento;
- retorno parcial `LQ_STOP_EXIT` e exatamente uma solicitação;
- invalidação da fronteira, aborto e replay na ordem causal;
- trace aceito idêntico à referência de uma instrução por callback;
- solicitador retornando false após fechar e destruir a sessão, também
  quando invocado por outra thread.

Os seis probes GCC/MSVC em 12, 16 e 168 MHz retornaram entre **695.092 e
9.856.832 instruções privadas**, antes dos 64 milhões. Essa contagem varia
com o escalonamento do produtor no Windows; não é comparação de desempenho
entre compiladores nem medição de speedup. O resultado aceito permaneceu
em 401 ciclos, duas IRQs externas e duas saídas MMIO, com SysTick zero nesse
perfil. O perfil anterior com SysTick ativo continua atendendo três vezes
e conserva seus traces antigos.

O teste não repete uma chamada longa depois de obter um retorno parcial:
o retorno pode chegar antes de a thread produtora atualizar seu contador.
Isso evita confundir uma corrida de contabilização do teste com necessidade
de executar outro orçamento privado.

## Campanha aceita e custo de build

Aceita: `campaign-v3` na raiz indicada por
`%TEMP%/lqemu-speculation-preempt-current.txt`.

| Grupo | Processos |
|---|---:|
| Fronteira, 16 cenários por compilador | 2 |
| Retenção do owner | 2 |
| Coordenação da interrupção | 2 |
| Entradas causais anteriores | 18 |
| Novo perfil: referência/preempção × três frequências × dois compiladores | 12 |
| Barreira de rollback anterior | 54 |
| Mutantes detectados | 3 |

Os testes de coordenação verificam chamada única, mutex do Core liberado,
reentrada, falha do callback sem perder entradas, espera pelo empréstimo,
thread dona, timer obsoleto/cancelado e registro retirado. Os mutantes
retiram as checagens de fila, de notificação ou a própria interrupção.
São três processos esperados como falhas, incluídos nos 93.

As v1/v2 reconstruíram os oito fontes de cada grafo com GCC e MSVC. A v2
acrescentou o controle negativo da interrupção e o tratamento do retorno
parcial. A v3 reforçou a evidência de EXIT/intervalo da chamada e reutilizou
sete objetos por compilador, recompilando o cliente alterado. O cache só
aceita um build completo anterior: verifica artefatos, dependências de cada
unidade, compilador e argumentos normalizados, preservando o build anterior.
Headers diferentes fazem o consumidor ser recompilado. Os três mutantes
foram compilados separadamente com GCC. Um compilador por vez, sem rebuild
nativo nem promoção do provedor. Não houve rebuild da aplicação inteira.

O runner anterior foi ampliado:

```text
python -B engine/integration/qemu-static/test_speculation_frontier.py \
  --native <relatorio-sdk> --checkpoint <relatorio-checkpoint-core> \
  --fence <relatorio-barreira> --causal <relatorio-entradas-causais> \
  --vs <Visual-Studio-BuildTools> --output <nova-campanha>
```

Opcionalmente, `--reuse-objects <relatorio-build-completo>` habilita o cache
verificado. O [manifesto público](execucao/r10-speculation-preemption/manifesto.json)
acompanha **114 entradas textuais**, incluindo seis traces decodificados.
SHA-256 do ZIP:

```text
3a630f8c1fe4a6ee41ff6cd9ce01dcc411df5bc41220472860e5b07a614788a4
```

Binários, corpos do SDK, stdout de compiladores e telemetria do PC não
integram o ZIP. O logger do computador foi preservado.

## Continuação

Faltam a reserva de todos os produtores e observadores reais, preempção dos
demais caminhos, aceitação atômica, lotes maiores e medição de ganho no
produto. IRQ100k, sete plataformas/fidelidade, lifecycle, pacing e soak
globais de MCU/FPGA/CLP/áudio/gráficos e SDK/fontes/notices/CI/distribuição
continuam abertos. A meta integral da auditoria permanece ativa.
