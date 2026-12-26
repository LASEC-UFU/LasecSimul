# Commit de probe no instante já aceito pelo Core

## Contrato implementado

`Scheduler::commitSpeculationAt` permite retirar um fence de rollback e
promover seu estado privado sob o mesmo mutex que protege o acesso ao
estado aceito. Antes, a saída de um callback protegido sempre executava
rollback: promover o checkpoint nativo separadamente deixaria uma janela
de observação ou um fence tentando abortar um checkpoint já encerrado.

A operação exige owner, token, ticket de polling e reserva de acesso
válidos. O instante informado deve ser exatamente o instante corrente do
Scheduler. O chamador precisa conferir que o resultado da CPU pertence a
esse instante. **O método não avança o relógio**, não estabelece ausência
de entradas contínuas e não substitui o aceite do solver.

O Scheduler desarma e drena interrupções emprestadas fora de `m_mutex`,
mantendo o acesso fechado. Depois, sob o mutex, revalida fila, entradas,
dirty, comandos, limites, pausa, owner tasks, relógio, geração e ticket.
Só então chama o participante. Em caso de sucesso, retira fence e ticket
antes de liberar observadores. Notificações posteriores ao ponto de
validação permanecem trabalho posterior; não executam callbacks aceitos
dentro do commit.

Uma recusa do participante ou uma exceção cancela o ticket, mantém a
reserva e exige restauração. O participante deve preservar a possibilidade
de aborto quando retorna `false` ou lança uma exceção. Após retornar
`true`, não pode exigir mais trabalho falível. Ele roda sob `m_mutex` e não
pode chamar Scheduler/observadores nem despachar MMIO para o Core. A
composição com timers/callbacks de outros provedores ainda precisa provar
esse requisito; o fixture nativo desta campanha não faz MMIO.

## Verificação

O runner `test_accepted_commit.py` compila em dois grupos independentes,
GCC e MSVC, com no máximo dois compiladores ativos. Ele não mede vazão.

- 20 processos repetem 14 cenários de commit, recusa, exceção, tempo
  passado/futuro, token/owner/reserva, fila comum/quiet, dirty, comando,
  limite, pausa e acesso concorrente: **280 cenários**.
- Os mesmos processos disputam commit e ingresso de eventos em
  **4.000 iterações**, preservando a ordem de publicação e a vida útil da
  interrupção.
- 14 processos regressam interrupção por acesso, acesso aceito,
  interrupção, polling, frontier, owner residente e Scheduler geral.
- 30 processos nativos regressam leitor/escritor/try, falha de restauração
  e preempção, em 12/16/168 MHz e nos dois compiladores.
- 18 processos nativos comparam promoção, recusa e exceção do participante
  nas mesmas frequências/compiladores. Comparam toda a RAM de 128 KiB,
  16 registradores, contador, `now_ps` e fase do relógio racional com
  execução de referência, sob a frequência fixa configurada no fixture.
- Três versões deliberadamente incorretas omitem validação, omitem o
  participante ou aceitam o parâmetro de tempo futuro. O teste deve
  rejeitar cada uma por uma asserção específica do contrato.

Na comparação nativa, o Core primeiro aceita o instante do resultado de
referência. Só depois o teste abre o checkpoint e calcula o estado que
pertence a esse instante. Não há circuito externo nem publicação de
estado futuro. A igualdade com a referência também é exigida após
recusa/aborto/replay. Isso é uma prova de composição do commit no tempo
já aceito, não uma autorização para executar adiantado no produto.

A promoção nativa cobre o perfil ARM M4F exclusivo. Ela não amplia
coortes/serviço nem certifica promoção de checkpoints de outras ISAs.

O teste hermético `scheduler_accepted_commit` integra o CTest padrão com
timeout de 30 s. O teste geral antigo possui uma comparação signed/unsigned
que o MSVC avisa com `/W4`; a supressão C4389 é limitada a essa unidade.
As unidades novas continuam compiladas com warnings tratados como erros.

As tentativas privadas anteriores foram preservadas e não são aceites:
`campaign-v1` parou em diagnósticos de compilação do teste; `campaign-v2`
recusou a requisição nativa porque o teste preenchia o campo reservado
em vez de `commit`. A requisição foi corrigida e a campanha completa
recompilada em `campaign-v3`, sem reaproveitar objetos dessas tentativas.

O main oficial foi recomposto com um compilador a partir do cache de
desenvolvimento. Isso não é um build limpo/CI independente. Os dois testes
herméticos, `scheduler_accepted_commit` e `scheduler_access_interrupt`,
passaram pelo CTest dessa configuração. Os artefatos registrados do main
foram conferidos antes e depois de acrescentar os artefatos desses testes;
seus hashes permaneceram iguais.

A regressão do main real passou em **18 processos / 32 épocas**, com Uno
e Leonardo, firmware Arduino original, fatores de 1,00x a 3,00x, Livre e
troca de taxa. Históricos digitais e analógicos, transições e quantidades
de linhas coincidiram com a referência da etapa anterior. A superfície
VS Code desse teste é mockada; não foi medido throughput nem áudio ao vivo.

Evidências: [manifesto](execucao/r10-accepted-commit/manifesto.json) e
[pacote textual](execucao/r10-accepted-commit/evidencia-texto.zip), com 162
entradas. SHA-256:
`2b1768f8009f2aad4ddb33997f1870d4dd194b2d919d78d50845139a4a37d9dc`.

## Escopo restante

O driver de produção continua com grants contínuos de uma instrução.
Reserva de domínio/aliases/produtores e aceitação de tempo futuro ainda
precisam ser integradas e verificadas antes de ampliar esses grants.
IRQ100k permanece no resultado anterior de 0,28–0,29x, sem nova medição
de throughput nesta etapa.

Os demais gates da auditoria integral permanecem abertos, incluindo
hardware e fidelidade, fatores/Livre entre domínios, áudio/gráficos,
soak/RSS, distribuição/notices e CI. A meta continua ativa.
