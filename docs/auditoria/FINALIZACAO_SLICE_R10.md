# Finalização/publicação do slice ARM — experimento R10

Foi testada uma candidata privada que reúne a finalização de icount e a publicação do relógio no BQL já adquirido para compor o resultado da execução. **Não houve ganho demonstrado e a candidata não foi promovida.** IRQ100k em tempo real, a regressão histórica e a meta integral permanecem abertos.

## Hipótese e implementação privada

O [perfil de preparação](IRQ_COMPILADORES_PREPARACAO_R10.md) mostrou custo na finalização nativa e nas aquisições do BQL. A referência fecha os contadores depois de retornar do slice; o wrapper checked exclusivo adquire o BQL novamente para publicar o relógio e despachar timers.

O gerador `experiment_slice_completion.py` acrescenta uma entrada interna opcional de conclusão. Depois de compor o stop/result, o callback fecha os contadores icount sob BQL e só então chama a publicação do relógio e o despacho de timers. Um indicador evita fechar duas vezes; se a execução for recusada antes do callback, a finalização continua no caminho anterior. O grant, a consulta de deadline, o processamento de trabalho CPU admitido e o resultado da instrução não são ampliados ou removidos.

A entrada interna anterior conserva seu caminho e continua sendo usada pelo serviço. A candidata muda o caminho checked exclusivo; não altera os headers ou tabelas da ABI pública. Isso não certifica por si a ordenação em todos os cenários concorrentes ou o conjunto de exports da DLL. Mover operações para dentro de uma região crítica exige validação mais ampla antes de qualquer promoção.

Foram gerados cinco arquivos próprios em pasta privada: três fontes C e duas declarações em headers internos. Recompilaram-se **três das 916 unidades**, reutilizando as outras 913, com closures dos includes verificadas e respostas de link vinculadas. Layouts públicos não mudam. Não houve rebuild integral, alteração do provider aceito, markers ou fonte canônico de produção.

## Comparação medida

O mesmo executável MSVC do benchmark anterior, provider de referência `b60dbb5ca5c37beb17d131d1ecf9fb4d6c804d19c93225d96002c7a6040743fe`, descritor e ELF próprio foram usados. Cada processo aquece por 100 ms virtuais e mede mais 100 ms, com HSI nominal de 16 MHz, TIM2 a 100 kHz, Livre, idle por deadline e elisão de pump vazio ligados. As compilações terminaram antes das medidas; não houve profiling durante os pares.

Passaram **14 pares/28 janelas**, com ordem referência/candidata alternada. Todas confirmaram dez mil IRQs na janela medida, o contador do aquecimento, IPSR esperado e restauração da afinidade do owner na CPU lógica 4.

| Bloco de sete pares | Mediana referência | Mediana candidata |
|---|---:|---:|
| Primeiro | 0,284373x | 0,283499x |
| Segundo | 0,285131x | 0,282506x |

A candidata foi mais rápida em **5/14 pares**. As razões candidata/referência individuais ficaram entre **0,92519 e 1,11511**; todos os pares foram mantidos. As medianas ficaram aproximadamente 0,31% e 0,92% abaixo da referência. A dispersão, frequência efetiva e interferência do host não foram isoladas. Esta rodada não coletou uma verificação própria de plano de energia antes/depois; não se atribui a variação exclusivamente à candidata nem se declara uma regressão causal de produção.

## Decisão e limites

Não há justificativa de desempenho para acrescentar essa complexidade à produção. O contador exato no fixture demonstra correção desse estímulo selecionado, **não equivalência geral** de MMIO, SysTick, outros timers, debug, cancelamento, rollback ou IRQ assíncrona. O corpus completo, clientes de ABI e reconstrução integral da candidata não foram executados, pois o gate inicial de ganho não foi atingido. A referência continua sendo o provider previamente aceito.

O resultado orienta evitar tratar a aquisição adicional de BQL como explicação suficiente do gargalo. A preparação e contabilização não podem ser simplesmente descartadas: incluem orçamento por deadline, avanço de tempo, limpeza de contadores e publicação de estado. Qualquer próxima especialização deve provar esses contratos e medir o ganho fora da instrumentação.

## Evidência e reprodução

[Manifesto](execucao/r10-finalizacao-slice/manifesto.json) e [pacote textual](execucao/r10-finalizacao-slice/evidencia-texto.zip): **816 entradas**, SHA-256 `5e92a8684c651aed137fc9f648b75bd492b62e2cb18f0b98519618b84e13208b`. Inclui comandos, hashes, logs de todos os pares, fontes próprios canônicos e candidatos, closures e resposta de link. Exclui binários, ELF/objetos, corpos do SDK e logs privados do PC. O logger privado permanece separado.

```text
python engine/integration/qemu-static/experiment_slice_completion.py --benchmark <comparação-GCC-MSVC> --output <pasta-nova>
```

O argumento aponta ao resultado de `benchmark_windows_irq_compilers.py`; builds nativos congelados e demais artefatos ali identificados continuam necessários. A meta integral permanece ativa, incluindo desempenho/IRQ100k, hardware e fidelidade, velocidades globais, lifecycle, distribuição/licenças/CI e os demais itens da auditoria.
