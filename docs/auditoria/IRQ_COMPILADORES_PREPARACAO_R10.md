# IRQ100k: compiladores do Core e preparação nativa — R10 parcial

Continuação: o [experimento de finalização/publicação sob BQL](FINALIZACAO_SLICE_R10.md) testou uma consequência deste diagnóstico. Não mostrou ganho e não foi promovido; os números abaixo permanecem os da medição anterior.

A comparação intercalada não mostrou vantagem de throughput para o Core GCC nesta carga. O passo seguinte separou a preparação e a contabilização do slice nativo em DLLs diagnósticas privadas. A regressão histórica 1,11x/1,71x e IRQ100k em tempo real continuam abertos; não houve alteração de grants, fronteiras, firmware ou provider de produção.

## Comparação controlada das composições

O runner `benchmark_windows_irq_compilers.py` liga um benchmark a cada grafo completo já aceito do [corpus GCC/MSVC](CORPUS_WINDOWS_GCC_MSVC_R02.md). Verifica os 80 objetos comuns, biblioteca de bridge, ferramentas, fontes, ELF, descritor e a closure nativa de 916 unidades. Finaliza ambas as compilações antes dos controles funcionais e das janelas medidas.

Os grafos usam seus flags Release efetivos, GCC `-O3` e MSVC `/O2`, e respectivas bibliotecas C++. Portanto, a comparação é entre as composições reais das toolchains; não isola uma única decisão de geração de código ou iguala todas as opções internas. O código do benchmark é o mesmo. Ambos usam o provider ARM aceito `b60dbb5ca5c37beb17d131d1ecf9fb4d6c804d19c93225d96002c7a6040743fe`, o mesmo descritor e o mesmo ELF próprio TIM2/HSI nominal de 16 MHz.

Foram **14 pares/28 janelas**, alternando a ordem GCC/MSVC. Cada processo aquece por 100 ms virtuais e mede outros 100 ms, em Livre, sem profiling. A IRQ é de 100 kHz. O owner usa a CPU lógica 4 e restaura sua afinidade anterior. O plano de energia foi conferido antes/depois e permaneceu igual; frequência efetiva e toda carga concorrente do host não foram isoladas. Não houve compilação durante a medição.

Ambos os executáveis recusaram antes da série o ELF de controle que incrementa o contador incorretamente. Todas as janelas positivas confirmaram **10.000 IRQs**, IPSR esperado, duração virtual e restauração da afinidade.

| Janelas por compilador | Mediana GCC | Mediana MSVC |
|---|---:|---:|
| Primeiras sete | 0,277955x | 0,285255x |
| Últimas sete | 0,278233x | 0,283777x |
| Série completa | 0,278081x | 0,283992x |

GCC foi mais rápido em 3/14 pares. As razões GCC/MSVC individuais ficaram entre **0,86004 e 1,04598**; todos os pares foram conservados. As medianas de GCC ficaram cerca de 2,56% e 1,95% abaixo das de MSVC nos dois blocos. Isso não invalida o ganho de portabilidade e correção cruzada, mas não sustenta escolher GCC como correção de desempenho para esse workload. Não se atribui causalmente o resultado ao histórico de outro backend, clock ou firmware.

## Perfil de preparação e encerramento do slice

`profile_irq_preparation.py` reutiliza o instrumentador nativo anterior e acrescenta cinco escopos em `arm_slice.c`: validação inicial, trabalho CPU admitido, `icount_prepare_for_run`, `icount_process_data` e o slice inclusivo. Recompila quatro unidades próprias em cada diretório diagnóstico, reutiliza as outras 912 e verifica as closures de includes das unidades geradas. O provider aceito, seus objetos e fontes permanecem intactos.

Foram três processos com stride 67 e três com stride 61. Ambos são coprimos aos períodos de chamadas observados; não se prova ausência de todo viés de amostragem. Cada processo confirmou dez mil IRQs na janela medida. Os contadores e durações abaixo abrangem **toda a vida do owner**, incluindo aquecimento e encerramento, e não só essa janela.

| Escopo inclusivo; mediana estimada em ms | Stride 67 | Stride 61 |
|---|---:|---:|
| engineRun | 498,618 | 503,803 |
| instanceRun | 388,079 | 389,618 |
| sliceTotal | 371,359 | 372,924 |
| runPrepared | 233,624 | 232,286 |
| Execução TCG dentro dos anteriores | 150,911 | 149,537 |
| Trabalho CPU admitido sob BQL | 23,331 | 21,049 |
| Preparação icount | 33,325 | 34,486 |
| Contabilização/finalização icount | 20,685 | 20,177 |
| Validação inicial do slice | 8,326 | 8,911 |

Por processo, esses cinco escopos novos e run tiveram **240.008 chamadas**; publicação/despacho de timers tiveram 520.016. Preparação e finalização são custos relevantes, mas este perfil não mostra que retirar somente um deles forneceria o ganho total necessário. Os escopos se sobrepõem, têm overhead de instrumentação e sofrem quantização; não se somam suas estimativas como parcelas exatas nem se usam as taxas das DLLs instrumentadas como benchmark de ganho.

O código nativo existente consulta o deadline ao preparar a allowance, mesmo quando o grant do Core é um ciclo. Eliminar essa consulta sem outro limite correto pode atravessar um timer entre bordas de CPU. A finalização contabiliza instruções e limpa os contadores nativos; trabalho admitido também pode publicar mapeamentos. Esses efeitos precisam ser preservados em qualquer especialização futura. O perfil orienta separar custo de validações/entrada e transações de preparação/encerramento; não autoriza simplesmente apagar essas operações ou executar efeitos no futuro.

## Resultado e limites

Evidências: [manifesto](execucao/r10-compiladores-preparacao/manifesto.json) e [pacote textual](execucao/r10-compiladores-preparacao/evidencia-texto.zip), **857 entradas**, SHA-256 `aaf5d7c54456450f517565b67ebc71c59c975a08b908cd59056fc7b7f5e94b62`. Inclui comandos, hashes, logs, fontes próprios do benchmark e dos instrumentadores, fontes diagnósticos gerados, closures e os resultados de todas as janelas. Exclui DLLs, executáveis, ELF/objetos, corpos dos SDKs e logs privados do PC. A conferência final verificou novamente a closure nativa e os artefatos aceitos. O logger privado do PC foi mantido ativo e separado.

O resultado desta etapa é diagnóstico: a composição GCC não melhorou esse benchmark, e a preparação/finalização nativa foi quantificada em vez de presumida como custo único. O código de produção, markers e referências nativas permanecem iguais. Permanecem pendentes IRQ100k em tempo real, comparação causal histórica, ganho sustentado, soak/RSS, sete plataformas completas, fidelidade física e distribuição/licenças/CI. A meta integral permanece ativa.

Reprodução, em diretórios novos:

```text
python engine/integration/qemu-static/benchmark_windows_irq_compilers.py --output <comparação> --pairs 14
python engine/integration/qemu-static/profile_irq_preparation.py --benchmark <comparação> --output <perfil>
```

Os builds e fontes nativos congelados, dependências e artefatos Core apontados pelos manifests ainda são necessários. Esta entrega não é uma recipe independente em máquina limpa.
