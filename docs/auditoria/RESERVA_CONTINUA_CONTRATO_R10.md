# Reserva contínua: restauração atual e contrato necessário

Status: diagnóstico executado e contrato proposto; rollback contínuo ainda
não implementado. A [meta integral](AUDITORIA_ARQUITETURAL_LQEMU.md) segue
ativa. Não há ganho novo de throughput nem correção de IRQ100k nesta etapa.

## Evidência no provedor aceito

O cliente próprio `engine/tests/cpu_checked_snapshot_time_client.c` foi
compilado com GCC, `-Wall -Wextra -Werror`, e executado sequencialmente em
12 processos: três frequências por DLL, no perfil principal e no perfil
com definição legada de exports. **Ambos usam relógio racional**; “legada”
aqui não significa o relógio binário64 antigo.

Provedor principal: SHA256
`8fa9ec1d86fb5f38cc3e6a65ec53f65b9485f8c235603153af34eeebe300b612`.
Provedor com exports legados: SHA256
`d4f2cf30645e69a85963f581fb6ca9a2a3db2f01ee5f18654b39009f8af7cf3c`.
As identidades foram conferidas antes e depois. Nenhum provedor, SDK ou
objeto aceito foi alterado, nem houve compilação nativa ou do Core.

O firmware próprio incrementa um registrador e escreve SRAM. Salva-se após
336 instruções, executam-se outras 336 e carrega-se o snapshot. Os tempos
abaixo são iguais nos dois perfis de DLL:

| Frequência física | Instante salvo | Após executar | Após `load` | Após repetir o trecho |
|---|---:|---:|---:|---:|
| 12 MHz | 28 µs | 56 µs | 56 µs | 84 µs |
| 16 MHz | 21 µs | 42 µs | 42 µs | 63 µs |
| 168 MHz | 2 µs | 4 µs | 4 µs | 6 µs |

`load` recupera PC, R0 e o contador de 336 ciclos; mantém o instante atual.
O tempo global serializado no snapshot também avança, em vez de voltar.
A SRAM permanece no estado posterior: ela é explicitamente excluída pelo
contrato existente. Copiar os 128 KiB salvos de volta, invalidar a região e
reexecutar produz registradores e SRAM idênticos ao trecho original, mas
consome tempo virtual novamente. Isso demonstra que copiar RAM e chamar
`load` não implementa rollback temporal.

Em cada processo, blob com assinatura corrompida retorna `-EBADMSG`, e
nível externo de IRQ divergente retorna `-EXDEV`, conservando PC, R0,
contador, relógio e toda SRAM: 24 recusas verificadas nos 12 processos.
Em seis dos 12 processos, a opção `require-rollback` retorna código 3 porque
o instante carregado difere do salvo. Eles formam pares com os outros seis
e estão incluídos nos 12, não somados a eles.
Não são seis testes positivos de rollback nem controles por mutação da DLL.
Todos os processos confirmam drenagem RCU e encerramento da thread.

As chamadas usam apenas as tabelas públicas. A leitura do tempo global
decodifica o formato privado ARM v2, com assinatura/versão conferidas;
isso não cria uma ABI pública de snapshots. As origens escolhidas são
inteiras em ns. Não foram ensaiados aqui snapshot fracionário, SysTick
ativo, entrada de IRQ em intervalo especulativo, MMIO, DMA, coortes,
Xtensa, AVR, solver ou gráficos.

## Por que a API existente não deve mudar silenciosamente

`clock_restore.inc` chama `lq_tcg_clock_translate` e aplica o relógio próprio
traduzido, preservando o global. `arm_restore.c` valida os níveis externos,
recusa formatos/modos incompatíveis e restaura CPU/NVIC/SysTick/DWT nesse
domínio temporal. `arm_restore_core.c` também usa tradução e exige uma CPU
e uma fronteira completada compatível. Essas garantias são úteis para
restauração no presente; trocar sua semântica por rewind quebraria os
consumidores e oráculos anteriores.

`arm_instance.c` limita save/load a Cortex-M4F. O despacho em
`arm_service_cpu.inc` retorna `-ENOTSUP` para SAVE/LOAD/HOLD/RELEASE.
Portanto, não se pode ligar um caminho global de rollback no Scheduler
baseado apenas na existência dos ponteiros save/load da tabela checked.

## Contrato da próxima implementação

A transação deve preservar a fronteira **aceita** do Core. Só o estado
especulativo pode ser descartado; eventos já publicados não podem voltar
no tempo. O primeiro domínio de implementação pode ser ARM exclusivo de
uma CPU, com recusa explícita dos demais, mas o aceite final continua
exigindo CPU/FPGA/CLP/solver/áudio/gráficos e as plataformas da auditoria.

1. Abertura na thread dona, fora de callbacks e locks do Core: token com
   geração, instante/fase aceitos e horizonte; todos os escritores e
   observadores do domínio precisam participar da reserva. Recusar antes
   de mutar quando a cobertura não estiver completa.
2. Captura de CPU, NVIC, SysTick/DWT, relógios próprio/global, bias e
   contadores/budgets nativos necessários; filas/timers e notificações
   também precisam de uma política explícita. Reaproveitar os decodificadores
   validados, sem confundir tradução de origem com rollback.
3. Preservação da memória mutável e de seus aliases. Na reversão, invalidar
   traduções afetadas por escrita guest, DMA ou restauração, incluindo
   código em SRAM e vistas compartilhadas. Restaurar só bytes não basta.
4. Execução até a menor fronteira reservada, interrompendo antes do primeiro
   MMIO que produziria efeito futuro. Nenhuma leitura com efeito lateral,
   saída elétrica, IRQ externa, linha de gráfico, áudio ou notificação
   pode escapar antes de aceitação.
5. Ao descobrir entrada anterior ao fim do lote, descartar a especulação,
   restaurar todos os domínios e repetir até a fronteira causal correta.
   A entrada descoberta e pedidos concorrentes de Stop/cancelamento não
   podem desaparecer por serem posteriores ao checkpoint.
6. Aceitação publica exatamente uma vez, na ordem/fase originais, e invalida
   o token. Aborto, erro parcial e fechamento retiram callbacks pendentes;
   token antigo, duplicado ou de outro contexto deve ser recusado.

Recuar o global nativo só é admissível dentro de um domínio especulativo
fechado, sem outro produtor ou observador. Uma API privada de transação
precisa provar esse isolamento antes de aplicar tal recuo. Para coortes,
é necessário reservar o domínio compartilhado, não salvar uma CPU isolada.
O `rollbackContinuousStep` de SignalRuntime não prova por si a cobertura
do estado do solver, dispositivos e filas do Scheduler.

## Gates para promover o caminho

Primeiro provar captura/aborto do domínio de relógio fechado, com campos
intocados nas recusas e teste que detecte deliberadamente omissão de um
campo restaurado. Depois agregar CPU/controladores/memória e testar IRQ
dentro do intervalo, timers ativos, frações, código automodificável e
cancelamento. Só então integrar reserva dos produtores reais no Scheduler,
comparando traces completos com grants de uma instrução, observadores e
duas CPUs. Cada perfil ainda sem cobertura continua no caminho conservador.

O benchmark IRQ100k deve vir depois da equivalência funcional: pares no
mesmo ambiente, todas as IRQs contadas e estado final idêntico. Acelerar o
relógio de parede nunca pode deslocar timestamps ou descartar amostras.
Os fatores 1,00x–3,00x e Livre continuam sendo pacing global do sistema;
5 minutos virtuais a 5,00x devem consumir aproximadamente 1 minuto real
quando houver capacidade do host.

## Reprodução e artefatos

`test_snapshot_time_contract.py` exige `--native` (relatório do provedor com
definição legada), `--reference` (replay aceito), `--descriptor` e `--output`
novo. Confere descriptor por hash no replay, DLLs e fontes antes/depois,
compila um cliente e executa os 12 processos. `publish_snapshot_time_contract.py`
publica relatório, comandos, logs funcionais e fontes próprios. Executável,
SDK, corpos de terceiros, stdout do compilador e telemetria do PC ficam fora.

Evidência: [manifesto](execucao/r10-snapshot-time/manifesto.json) e
[ZIP textual](execucao/r10-snapshot-time/evidencia-texto.zip). O pacote contém
17 entradas textuais. Esta etapa identifica um requisito antes ausente da
extensão de rollback; não é aceite de lookahead contínuo ou da auditoria.

## Avanço posterior: primitiva privada do relógio

A [reserva de relógio nativo](RESERVA_RELOGIO_NATIVO_R10.md) implementa e
exercita congelamento global, aborto exato com fase e confirmação em uma
CPU racional sem timers. O cliente combina aborto de relógio com o load
existente e restauração manual de SRAM para repetir um trecho sem cobrança
duplicada de tempo. Passaram três cenários de reserva, três regressões de
load e cinco controles por mutação. É um passo do primeiro gate, em DLL
experimental; não fecha timers, dispositivos, produtores do Core ou coortes,
nem altera a semântica original de save/load ou autoriza grants maiores.
