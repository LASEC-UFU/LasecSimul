# Checkpoint limitado pelo SysTick ativo

A composição privada ARM agora admite SysTick nativo ativo: reserva somente
até o próximo evento e mantém o ptimer na posição original da fila. Passaram
**26 processos**. Isso amplia o [checkpoint anterior](CHECKPOINT_ARM_AGREGADO_R10.md),
sem promover a DLL ao produto, aumentar grants do Core ou fechar a auditoria.

## Limite temporal e fila

`lq_tcg_clock_reserve` conserva o contrato anterior, sem timers. A nova
`lq_tcg_clock_reserve_window` exige que o prazo fornecido corresponda ao
próximo evento virtual estritamente futuro. A conversão usa o relógio
racional completo, incluindo sua fase, e calcula quantas unidades guest
alcançam a borda por arredondamento para cima. A instrução que chega à borda
pode concluir; nenhuma unidade seguinte é admitida antes da resolução.

O checkpoint deriva o prazo do SysTick decodificado e só ativa se ele for o
próximo prazo nativo. O orçamento admitido no run é limitado ao restante da
janela. Antes/depois de slices, a validação conserva o global, bias, taxa,
deadline e hold. Publicação/confirmação recusam ultrapassar a borda selada.
O caminho de aborto continua permitindo recuperar o estado próprio se houver
ultrapassagem acidental; essa recuperação de erro não foi injetada no ensaio.

`arm_checkpoint_ptimer.inc`, compilado dentro da unidade dona do ptimer,
confere enabled, limit, delta, períodos, last/next e expiry com o plano salvo.
Como MMIO e despacho nativo não cruzaram a reserva, o timer não mudou. No
aborto, o checkpoint restaura CPU/controladores/backing, mas **não** chama
timer_del/timer_mod para esse ptimer. Assim evita mudar empates e gerar
notificações de rearme sem necessidade.

Confirmar publica o próprio no global. O chamador precisa então despachar os
timers vencidos antes de expor observações ou executar outra unidade guest.
O hook da campanha efetua esse despacho na thread dona/BQL e verifica
COUNTFLAG e SysTick pendente no NVIC, antes de retomar o guest. Não se trata
de um novo dispatcher de timers no Core.

## Referência, aborto e confirmação

Firmware próprio configura SysTick com reload 127, habilita IRQ e executa
um laço que incrementa R0/escreve RAM. O handler incrementa R6. As primeiras
nove instruções configuram os registradores; mais cinco atravessam a
recarga inicial de contagem zero, ainda sem handler. O checkpoint começa no
ciclo 14 e alcança o estouro que efetivamente gera IRQ no ciclo 137.

| Frequência | Origem própria, ps | Borda concluída, ps | Unidades admitidas |
|---|---:|---:|---:|
| 12 MHz | 1.166.666 + 2/3 | 11.416.666 + 2/3 | 123 |
| 16 MHz | 875.000 | 8.562.500 | 123 |
| 168 MHz | 83.333 + 7/21 | 815.476 + 4/21 | 123 |

Para cada frequência, foram executados três processos:

- Referência: sem checkpoint, com grants de uma unidade.
- Aborto: solicita 4.096 unidades, recebe somente a janela de 123; outra
  solicitação de uma unidade executa zero. O timer e a IRQ permanecem sem
  despacho. Aborta com pedido real de saída presente, recupera os 16
  registradores, 128 KiB de backing, contador e relógio/fração, e repete.
- Confirmação: executa a mesma janela, confirma e despacha o timer. O handler
  ainda não executou no trecho especulativo; o NVIC só recebe a IRQ após
  confirmar. Depois completa o mesmo total aceito da referência.

Os três terminam em 714 ciclos aceitos, com cinco execuções do handler.
O driver compara os 16 registradores, instante/fase/denominador e **todos os
128 KiB byte a byte** entre referência, aborto e confirmação, por frequência.
Não se limita ao fold impresso no stdout. Os arquivos RAM ficam privados;
seus SHA256 constam no relatório. Não há alegação de identidade de RAM entre
frequências físicas diferentes, nem de ciclos físicos exatos de silício.

As consultas de tempo nas extremidades usam o caminho nativo normal. Durante
a reserva, os valores de tempo impressos pelo hook são diagnósticos derivados
do clock salvo e dos ciclos, como na campanha anterior.

## Ordem em empate

Um timer testemunha é inserido no mesmo instante do SysTick, depois dele,
antes da reserva. Na confirmação ou na repetição após aborto, ele precisa
observar que o callback do ptimer já passou por aquela borda. O teste lê
`last_event` por um helper privado da unidade dona, sem duplicar seu layout.
Verifica uma chamada da testemunha e ordem preservada em todos os processos.

COUNTFLAG sozinho não é um oráculo suficiente de ordem: a primeira borda do
ptimer pode recarregar o contador sem gerar SysTick. A campanha final começa
depois dessa recarga e ainda exige IRQ pendente após confirmação. Isso
separa a verificação da fila da verificação de entrega da interrupção.

Dois mutantes separados são rejeitados com código 73:

- Remover e reinserir o ptimer no aborto desloca-o para depois da testemunha;
  a ordem observada na repetição fica errada.
- Retirar uma unidade do cálculo da janela faz a confirmação ocorrer cedo;
  a testemunha/IRQ esperada ainda não pode ter sido despachada.

São **nove processos de timer + 15 regressões + dois mutantes = 26**.
As regressões repetem os 12 cenários do checkpoint anterior e três clientes
de load no presente na DLL nova. Elas conservam MMIO/aliases/código SRAM e
a semântica legada de snapshots nos escopos antes declarados. Os positivos
confirmam encerramento/drenagem RCU; mutantes terminam deliberadamente e não
são evidência de teardown normal.

## Composição e artefatos

`test_active_systick_checkpoint.py` recebe `--native`, `--checkpoint`,
`--clock` e `--output` novo. Recompila relógio, instância e ptimer: três
unidades, com 719 objetos reutilizados de composições identificadas por hash.
Cada mutante recompila uma unidade adicional. Cliente GCC com Werror;
compilações/campanhas sequenciais, um compilador por vez. Sem MSVC, rebuild
integral, corpus completo ou medição de throughput nesta etapa.

As fontes/objetos gerados das campanhas anteriores e suas identidades foram
conferidos para reuso. Seus inputs canônicos no checkout podem ter avançado
intencionalmente; não são apresentados como reexecução desses scripts antigos.
O driver registra os fontes atuais, os novos fechamentos e os relatórios
antecessores. Confere o SDK/grafo nativo base antes/depois. Nenhum artefato
aceito, SDK ou provedor instalado foi alterado.

Evidência: [manifesto](execucao/r10-active-systick/manifesto.json) e
[ZIP com 43 entradas textuais](execucao/r10-active-systick/evidencia-texto.zip).
SHA256:
`f61e788053970d03222b6b854e3f5b53acd8639534c8c2c0fd5fd08a8c034e82`.
Publicados comandos, fechamentos, logs funcionais e fontes próprios. Não há
DLLs/objetos/executáveis, RAM binária, corpos SDK/QEMU, stdout do compilador
ou telemetria do PC. Os helpers de testemunha/requeue são exclusivamente de
teste e não devem integrar a distribuição.

## Limites

O suporte ensaiado é uma CPU M4F exclusiva, relógio racional e SysTick nativo,
com janela que termina no próximo evento. Não executa através de uma IRQ
interna durante a especulação; isso exigiria reservar/restaurar mais domínios.
Não aceita binding de timer Core, coortes, DWT habilitado ou mudança de clock
na reserva. Não certifica múltiplos timers/periféricos arbitrários, acessos
MMIO divididos/atômicos, entrada externa tardia, DMA ou WFI/idle reservado.

A reserva dos produtores/observadores do Core continua necessária antes de
ligar lotes contínuos. Sete plataformas/fidelidade, lifecycle terminal,
IRQ100k/velocidades globais, soak/RSS e SDK/fontes/notices/CI/distribuição
permanecem abertos. A meta integral continua ativa; não há ganho novo de
velocidade medido ou alegação de tempo real.

## Avanço posterior: sessão do Core

A [API opcional de checkpoint no Core](CHECKPOINT_API_CORE_R10.md) expõe
query/begin/resolve por geração/token e valida o loader. Dezoito processos
de Session GCC/MSVC usam a API real sem acionar hooks, com referência,
aborto e confirmação; o total da campanha é 54 com ausência, rejeições e
regressões. A PE conserva os 204 ordinais anteriores e acrescenta lookup
no 205. O provedor continua privado: reserva de produtores/observadores e
grants do Scheduler ainda não foram ligados.
