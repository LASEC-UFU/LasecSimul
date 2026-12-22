# R01/R04: idle, SysTick e IRQ no serviço compartilhado

Em 22/12/2026, a rota experimental de serviço passou a implementar idle racional com a fila nativa de timers. O [Scheduler de coortes](SCHEDULER_SERVICO_R01.md) foi exercitado com dois cores em WFI, despertar por SysTick/NVIC, peer executando e cancelamento. Esse avanço não seleciona automaticamente a rota no circuito da aplicação e não conclui R01/R04 ou a auditoria.

## Mudanças implementadas

`arm_instance.c` admite idle somente no domínio de serviço verificado, no owner, entre slices e com clock racional. Mantém as verificações de halt/work, contadores, overflow, primeiro deadline nativo e limite imposto pelos peers ativos. O método de idle da tabela pública copia a saída somente em sucesso. O modo legado recusa essa rota com `ENOTSUP`; os métodos do runtime checked exclusivo continuam pelo caminho anterior.

`clock_idle_retained` conserva o maior entre o instante global atual e o alvo de idle. Um core adormecido pode recuperar seu atraso sem fazer a fronteira global recuar, inclusive na cauda fracionária. A transação não cobra instruções; os ciclos de idle são contabilizados separadamente. Timers nativos são atendidos sob BQL depois da transação. As funções genéricas anteriores conservam sua política, sem habilitar essa variante para chamadores arbitrários.

Foi corrigido um bloqueio de lifecycle: resetar uma sessão em fechamento deixava seu CPU nativo participando da timeline. O binding `DRAINING`/`DORMANT` agora marca o CPU como halted depois do reset, enquanto seus mapas terminam de drenar. O peer pode continuar em idle após o cancelamento; o reset explícito da próxima sessão reativa o CPU. Isso não é encerramento do serviço nem reinicialização de registries.

O header `cpu_service_time.h` publica uma capacidade de sincronização separada, `LqCpuServiceSyncApi`, versão 1, de **24 bytes em Windows x64**. A API de serviço permanece com 64 bytes; a API de leitura temporal, com 16 bytes, e sua amostra, com 120 bytes. A leitura anterior continua sem efeitos laterais.

- `join`: em um binding admitido, resolve a fronteira já concluída e a reinserção nativa antes do próximo grant. Não executa instruções, cobra ciclos, dispara timers ou faz warp para um futuro arbitrário. O Core amostra a nova posição e recalcula o orçamento antes de executar.
- `begin`: exige todos os bindings fechados. Drena trabalho nativo admitido de TLB/AS que pode ter sido enfileirado no peer já estacionado, com limite de passagens; não executa firmware. Alinha os clocks ao maior instante próprio/global já concluído, preservando sua fase. Trabalho/IRQ pendente ou deadline nativo que seria atravessado recusa a operação; não é descartado silenciosamente.

`CheckedCpuService` valida a nova tabela e exige sincronização quando o provedor anuncia idle. `CheckedCpuScheduler` a usa para iniciar uma época e preparar o despertar. Saltos de reinserção são observados em `Result::rejoins`, sem inventar instruções/ciclos. A contabilidade continua conferindo geração, contador e relógio nativos; a adoção de tempo depois de um despertar fica limitada ao global já concluído e ao tempo aceito pelo Core.

As flags opcionais de idle/timer agora são anunciadas pelo provedor. Descrevem a capacidade no perfil racional ensaiado, não suporte universal a todos os modos ou produtores. Alteração de frequência e snapshot do serviço continuam sem capacidade anunciada. O serviço segue único por processo e terminal depois do shutdown; sessões/coortes são reutilizáveis antes disso.

## Evidência executada

O [manifesto](execucao/r01-service-idle/manifesto.json) e o [ZIP textual](execucao/r01-service-idle/evidence.zip) conservam fontes próprias congeladas, comandos, hashes, logs e seis tentativas de desenvolvimento sem aceite.

| Gate | Resultado |
|---|---|
| Reconstrução nativa completa | 916 unidades, sem reutilizar objetos nativos; unidades nativas alteradas sem warnings |
| Clientes básicos/ABI, GCC e MSVC, clocks legado/racional | 16 execuções aprovadas; ABI e recusas/cópia/owner/fechamento preservados |
| Idle: 2 compiladores × 2 perfis × 6 fatores × 6 modos | 144 casos, 3 coortes de 2 sessões por caso: 864 sessões lógicas |
| Fronteira temporal no ensaio de idle | 41.832 leituras: global monotônico e sem ultrapassar o Core aceito |
| Regressão de coortes com MMIO entre MCUs | 96 casos, 576 sessões lógicas |
| Driver/Scheduler legado | 216 casos aprovados |
| Capacidade temporal ausente/clock legado | 4 recusas esperadas aprovadas |
| ABI de serviço com um core | 4 casos GCC/MSVC × legado/racional |
| Clientes/lifecycle nativos do caminho legado | 12 observações aprovadas, incluindo SysTick, idle e snapshot do cliente antigo |
| Três controles nativos deliberadamente incorretos | 12 rejeições esperadas no host real, sem aceitar timeout como detecção |

Os perfis temporais são o descritor de construção M4/F405 a 16 MHz e a variante de construção a 12 MHz para fases fracionárias. Não se aprova um novo chip físico por mudar esse clock. Os fatores são `1`, `1.5`, `2`, `2.5`, `3` e `0` (Livre); dados, timestamps e ordem dos traces precisam coincidir por perfil/modo entre fatores e compiladores. Não se mede throughput sustentado desses fatores.

Os seis modos de idle são: SysTick nos dois cores, SysTick com peer executando, IRQ externo nos dois cores, IRQ externo com peer executando, cancelamento em instantes distintos e cancelamento do timer por firmware antes de WFI. O firmware programa SysTick/NVIC por instruções reais, executa os handlers, publica o recibo por MMIO e chega ao breakpoint. O ensaio verifica registradores, recibos únicos, instruções executadas, ciclos de espera, timestamps limitados e continuidade do peer. Cada binding devolve os backings, e o terceiro fechamento termina o serviço.

Os controles alteram somente cópias diagnósticas: cobrar um ciclo extra no idle, omitir o alinhamento de época e manter o CPU dormente na timeline. O host detecta, respectivamente, divergência de contador, clocks próprios não alinhados ao global e recusa da época. Os objetos nativos reutilizados nesses diagnósticos são declarados; a aceitação positiva recompila toda a composição. O encerramento dos processos negativos com falha não é aceite de teardown.

Os ensaios iniciais encontraram reinserção durante a preparação nativa, clocks distintos entre coortes, trabalho TLB/AS deixado no peer e o CPU dormente prendendo a timeline. Foram corrigidos os protocolos e o estado nativo; não se removeram as verificações de contador/horizonte nem se ampliaram os limites do oráculo para aprovar os erros. Diagnósticos passaram a usar somente ABI durante o desenvolvimento, além do host de idle focado; o aceite final voltou à matriz completa e à reconstrução sem objetos reaproveitados.

## Reprodução e limites

Com os toolchains/pacote local descritos nos marcos anteriores e saídas novas:

```powershell
python engine/integration/qemu-static/test_service_api.py --baseline <servico-temporal-anterior> --output <nova-composicao> --descriptor <stm32f405-v3.lqchip> --time-matrix --full --jobs 16
python engine/integration/qemu-static/test_service_idle.py --provider <nova-composicao/build/lqemu-cpu-arm.dll> --descriptor <stm32f405-v3.lqchip> --fractional-descriptor <perfil-12MHz.lqchip> --output <nova-matriz>
```

`test_service_scheduler.py` repete a regressão com os modos `normal cancel read-throw commit-throw`; o antigo `idle-refused` é substituído pela campanha de idle suportado, sem contá-lo como aprovação desta capacidade. `test_service_idle_compat.py` verifica ABI de um core e clientes antigos. Para controles, usar `test_service_api.py --abi-only --time-control idle-charge|epoch-noop|dormant-live`, sem `--full`, com clock racional, e executar `run_service_idle_controls.py` nos hosts focados congelados. `collect_service_idle.py` verifica fontes, objetos, hashes, matriz e traces antes de publicar o ZIP.

A fila nativa mantém precisão pública em nanossegundos e suas regras de quantização. Os relógios próprios preservam fase racional, mas isso não prova ciclos/latências exatos de silício ou equivalência entre todos os produtores de IRQ. O oráculo confere limites temporais e traces estáveis do modelo; não certifica fidelidade física. O custo da rota settled de um ciclo por grant e das consultas ainda precisa de medição/otimização. A regressão IRQ de 100 kHz não foi reavaliada nesta rodada.

Permanecem os gates de seleção no circuito da aplicação, demais produtores/filas, reset em operação, mudanças de clock, DMA, backpressure, falhas nativas parciais, soak e 1.000 ciclos. F411, Xtensa LX6/LX7, AVR e SAM3X exigem seus próprios perfis/corpus. Fatores/Livre em gráficos, FPGA, CLP e áudio, distribuição reconstruível e licenças continuam no escopo integral. O Git recebe apenas código próprio e evidência textual; os binários/pacotes de fontes de terceiros permanecem locais e não constituem uma distribuição aprovada.
