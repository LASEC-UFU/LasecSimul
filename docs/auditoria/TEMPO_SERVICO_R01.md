# R01/R04: leitura do tempo do serviço

A integração temporal precisa distinguir três estados: relógio físico persistente do core, fronteira global do serviço e contador do binding da sessão. Abrir outra sessão reinicia o contador do binding, mas não reinicia o relógio do serviço. Um core dormente também pode conservar relógio próprio anterior à fronteira global; a reinserção nativa na timeline pode avançá-lo até essa fronteira. Somar apenas ciclos desde zero no Core perderia essa origem.

`cpu_service_time.h` define uma capacidade opcional de leitura, separada da ABI de 64 bytes do serviço. `LqCpuServiceTimeApi` tem 16 bytes em Windows x64 e retorna `LqCpuServiceTimeSample` de 120 bytes. A amostra contém relógios próprio/global com fase racional, bias nativo, índice, estado de binding, ciclos da sessão e geração monotônica do slot. A geração aumenta somente depois de um binding bem-sucedido; não muda com consultas ou recusas.

A leitura ocorre em uma transação BQL, no owner e entre slices completos. Não publica tempo, dispara timers, ajusta frequência, reintegra CPU nem executa firmware. Falhas preservam a saída. O modo legado recusa a amostragem exata com `ENOTSUP`. `CheckedCpuService::sampleTime` fornece a mesma capacidade ao Core; a ausência da extensão num provedor anterior também é uma recusa explícita.

A amostra é coerente por chamada, sem promessa de snapshot atômico entre chamadas distintas. Os valores têm origem nativa, e o bias se aplica à projeção nativa em nanossegundos. Não são automaticamente timestamps absolutos do circuito. A integração seguinte deve fixar uma origem/época por binding, respeitar reinserções, horizontes e produtores do Core, e comparar traces com IRQ/timers/idle/reset/clock e dois MCUs.

## Validação executada em 22/12/2026

O [manifesto](execucao/r01-service-time/manifesto.json) e o [ZIP textual](execucao/r01-service-time/evidence.zip) registram a reconstrução das 916 unidades nativas, sem reutilizar objetos, e a matriz GCC/MSVC × legado/racional × normal/fronteira/exceção/ABI: 16 execuções aprovadas. São 12 execuções do Core com 65 sessões cada, totalizando 780 sessões lógicas; seis execuções racionais fizeram 1.548 leituras aprovadas. Os quatro clientes C validaram a ABI de serviço de 64 bytes e a extensão temporal de 16 bytes com amostra de 120 bytes. As recusas preservam a saída, inclusive antes do start, depois do close, em índice inválido e no owner incorreto do host.

O oráculo do Core calcula o avanço exato de quatro ciclos a partir do máximo dos relógios próprio/global observados no início do binding, incluindo a fase. Confere também o contador reiniciado, as 64 gerações sucessivas, a imutabilidade de leituras repetidas e a preservação do relógio após tornar o slot dormente. No modo legado, a leitura é recusada e não há aceite de fase racional; o campo fixo `generationChecked=64` do log identifica o laço configurado e só corresponde a verificações de geração no ramo racional.

Um cliente C adicional, compilado com GCC e MSVC, usa um **perfil de construção a 12 MHz**, sem alegar que esse seja o clock de reset do STM32F405 físico. Seu período é `250000/3 ps`: após um ciclo, o core 0 tem `83333 + 1/3 ps`, enquanto o core 1 e a fronteira global ainda estão em zero. Após alternar os cores e executar outro ciclo, a fase do core 0 é `2/3 ps`. O teste verifica a distinção próprio/global, a conservação da fase no slot dormente e a segunda geração antes de CPU start.

Três controles diagnósticos alteram somente cópias locais: próprio substituído pelo global, geração zerada e saída sobrescrita numa recusa. Cada controle foi rejeitado pelos seis casos do Core, totalizando 18 rejeições esperadas, sem aceitar timeout como detecção. As cópias alteradas, comandos e logs estão no ZIP. Esses diagnósticos reutilizam objetos explicitamente; a composição positiva final recompilou todos os objetos nativos.

O novo host também passou em dois casos com a DLL pública anterior, que não tem a extensão temporal: o acesso opcional retorna `ENOTSUP` e as sessões continuam utilizáveis. Outros 12 casos nativos repetiram o contrato exclusivo/terminal do caminho legado usando o novo provedor. A DLL de referência original e os cinco artefatos protegidos continuam inalterados. Os 108 casos antigos do Scheduler e o CTest portátil do marco anterior não foram contados como reexecuções desta rodada.

## Reprodução e próximo gate

Executar com os toolchains e o pacote local descritos em [R02](RECONSTRUCAO_NATIVA_R02.md), sempre em diretório de saída novo:

```powershell
python engine/integration/qemu-static/test_service_api.py --baseline <servico-publico-anterior> --output <saida-nova> --descriptor <stm32f405-v3.lqchip> --time-matrix --full --jobs 16
python engine/integration/qemu-static/test_service_time_extra.py --final <saida-nova> --baseline <servico-publico-anterior> --descriptor <stm32f405-v3.lqchip> --output <saida-extra-nova>
```

Para controles, usar outra saída com `--time-control global-as-own`, `generation-zero` ou `error-output`, sem `--full`. Os dois primeiros precisam de `LASECSIMUL_LQEMU_CLOCK=rational`; o terceiro usa `legacy`. O resultado `passed=false` é esperado nesses controles e precisa vir das recusas registradas pelo oráculo. `collect_service_time.py` verifica fontes, dependências, objetos, executáveis, logs e controles antes de gerar o pacote textual. Os arquivos binários permanecem locais; o ZIP não contém binários nem fontes brutas de terceiros.

A leitura não anuncia `CLOCK_OPS` de CPU e não aprova alteração de clock, Scheduler, causalidade do circuito ou velocidades globais. O [serviço público anterior](SERVICO_PUBLICO_CORE_R01.md) e seus limites permanecem como referência. Próximo gate: o Scheduler deve ancorar cada binding na origem observada e conduzir os produtores e cores até um horizonte comum, com traces de entradas/saídas, timers/IRQ/idle e cancelamento. Esta entrega fornece observabilidade necessária, sem substituir essa integração. R01, R04 e a auditoria completa continuam abertos.
