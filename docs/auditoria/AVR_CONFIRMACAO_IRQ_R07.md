# Confirmação de IRQ concluída — pré-requisito Timer0, R07 parcial

O estudo do Timer0 mostrou que publicar o nível da IRQ não basta para modelar seu reconhecimento. As flags associadas precisam acompanhar a entrada efetiva no vetor, conforme os contratos dos [ATmega328P](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/DataSheets/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf#page=88) e [ATmega32U4](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7766-8-bit-AVR-ATmega16U4-32U4_Datasheet.pdf#page=109). Não se pode limpar uma flag apenas por iniciar um plano, ou deduzir a aceitação pelo PC atual.

Esta entrega implementa a confirmação CPU→host, **não o Timer0**. Registradores, prescaler, modos, deadlines/fontes de IRQ do timer e firmware Arduino/millis continuam pendentes.

## Contrato implementado

`cpu_step_events.h` define uma tabela opcional própria, versão 1, com `completed_irq(cpu, token, &line)`. Uma conclusão positiva bem-sucedida publica o token executado e a linha de interrupção admitida, ou `LQ_CPU_STEP_NO_IRQ` quando houve uma instrução normal. A decisão usa o estado congelado do CPU na admissão; mudanças posteriores de níveis/prioridade não alteram esse recibo.

O recibo só aparece depois de finish. Begin, cancelamento, breakpoint, saída que impede a execução e finish recusado/falho não publicam um novo recibo. O último permanece consultável até outra conclusão/reset; a consulta é idempotente e não limpa nenhuma flag. Cabe ao host entregar cada token concluído uma vez. Reset invalida o recibo anterior sem reciclar os tokens do planejador. Tokens inválidos, thread incorreta e reentrada preservam a saída e retornam erro.

As tabelas checked v2 e step v1 mantêm seus layouts/versões. A DLL antiga continua utilizável quando o consumidor não exige a nova capacidade. Um consumidor que a exige é recusado antes de preparar memória/resetar/executar a CPU, em vez de prosseguir sem reconhecimento de IRQ. O padrão mantém AVR desligado.

O Core descobre/valida a capacidade na Session. `CheckedCpuScheduler::Board::acceptedInterrupt` recebe a linha após o passo confirmado no instante aceito, fora da chamada nativa. Um contrato privado opcional `CheckedIrqAcceptance` liga essa notificação ao McuComponent e permite ao futuro periférico atualizar sua flag e republicar consequências. Nenhum adaptador de chip passa a limpar flags de Timer0 nesta etapa. A ponte McuComponent foi compilada/regredida; a aceitação temporal foi exercitada diretamente no Board do Scheduler, sem alegar um controlador de timer completo.

O modelo continua instrução-atômico: o efeito do reconhecimento pertence à conclusão da entrada de IRQ. Não se certificam fases físicas de barramento ou coincidências de bordas de um Timer0 ainda não implementado.

## Evidência

- **Engine/host GCC e MSVC:** 63/63 testes opt-in por compilador. O teste estático/DLL verifica consulta antes/depois de finish, IRQ congelada apesar de retirada/chegada de outra linha, repetição de consulta, thread incorreta, reentrada durante I/O, cancelamento, reset e falha da entrada por pilha inválida.
- **Scheduler:** 112 casos RC/rollback/multiciclo/IRQ/cancelamento nos dois modelos e fatores/troca. A entrada de IRQ confirma uma única linha no instante aceito de 375 ns, após o solve publicado, mesmo que seu nível tenha caído em 200 ns. Instruções comuns e planos cancelados não acionam a confirmação; a callback pode publicar o nível de IRQ sem erro de reentrada nativa.
- **Controles:** 20 variantes compiladas foram rejeitadas por comportamento. Incluem confirmação suprimida, uso indevido dos níveis atuais e publicação precoce do recibo. Permanecem os controles anteriores de ABI, owner, I/O e planejamento.
- **Compatibilidade:** quatro recusas de capacidade com a DLL antiga, antes de prepare/ciclos e com handle fechado; quatro execuções CRT adicionais pela API legada na mesma DLL. Também passaram 42 regressões do host ARM e a matriz padrão de loader/38.912 execuções CRT/152 GPIO. [Manifesto da ponte](execucao/r07-avr-irq-receipts/manifesto.json).
- **ABI entre compiladores:** quatro casos cruzam host GCC/provider MSVC e host MSVC/provider GCC, com os dois modelos, exercitando a tabela nova e o teste de planejamento completo. [Manifesto cruzado](execucao/r07-avr-irq-receipts-cross/manifesto.json).
- **Experimento desligado:** builds novos GCC/MSVC passaram em 55/55 testes por compilador e nas recusas/imagens de loader. [Manifesto padrão](execucao/r07-avr-irq-receipts-default-off/manifesto.json).
- **Core MSVC completo:** grafo comum recompilado em pasta nova; 60 inicializações AVR de circuito, 32 por IPC e 12 cenários F411 passaram com providers anteriores. A mesma matriz passou com os providers novos; Ninja reutilizou os objetos/binaries inalterados do Core nessa segunda rodada. O Core instalado, providers anteriores e artefatos protegidos foram conferidos preservados. [Providers anteriores](execucao/r07-avr-irq-receipts-core-legacy/manifesto.json), [providers novos](execucao/r07-avr-irq-receipts-core-new/manifesto.json).

Na campanha principal, o cache GCC isolado da primeira tentativa foi reaproveitado após corrigir os callbacks vazios de um teste de recusa; 92 objetos mantiveram o hash. O MSVC foi construído em pasta nova. `test_avr_loader.py --reuse-builds <pasta>` só reaproveita projetos CMake iguais e registra identidades dos objetos. Não se confunde essa reutilização com dois builds limpos.

Para reproduzir a campanha: `test_avr_loader.py --output <nova-pasta> --avr-checked --arm-provider <dll-arm-aceita> --legacy-avr-provider <dll-avr-anterior>`. Sem `--avr-checked`, verifica o padrão desligado. Comandos e hashes constam dos manifests; só texto/manifestos são publicados, não executáveis ou fontes de terceiros.

## Ganhos, custos e próximos gates

A ponte fornece informação explícita para o reconhecimento de flags, preservando cancelamento e admissão congelada. Há metadados adicionais por conclusão e consulta quando a capacidade é exigida; não houve benchmark de throughput nesta entrega. Não se resolve IRQ100k nem se promete 1x..3x sustentados.

O próximo passo de R07 é o Timer0 com registradores, relógio/prescaler, flags, deadlines e uso deste reconhecimento no adaptador, seguido de firmware/corpus. Permanecem abertos os demais periféricos/ISA/placas, comparação independente, Xtensa/Due/F411 completos, composição, velocidades globais/áudio, soak, precisão/bancada e distribuição/licenças da auditoria integral.
