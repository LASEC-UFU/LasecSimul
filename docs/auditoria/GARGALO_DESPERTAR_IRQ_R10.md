# Gargalo do despertar e do prefixo IRQ — R10

Continuidade: a [fronteira nativa e o limiar de custo](BLOCOS_AMORTIZADOS_IRQ_R10.md)
permitiram atravessar a entrada no piloto e medir a combinação. Conservar blocos
de duas instruções foi caro; o mínimo 4 reduziu 40.000 para 19.999 blocos e trouxe
ganho pareado de 16,17% sobre a versão curta. Os dados abaixo são o diagnóstico
histórico anterior, não o estado final dessa combinação.

## O que foi medido

Instrumentação privada do CheckedRuntime gerenciado atual, ligado ao Main da
etapa [de tratamento de falha](FALHA_PRE_EVENTO_R10.md), sem alterar o provedor
nativo. Seis processos diagnósticos: três com o planejamento atual e três com
uma tentativa de planejamento no despertar. Cada composição inclui um processo
com tracing e snapshot, comparado à referência gerenciada anterior. RAM completa,
17 registradores, contador/clock e MMIO/timestamps permaneceram equivalentes.

Não houve benchmark de throughput nesta etapa. O último resultado sem
instrumentação continua sendo **0,328767x**, da campanha anterior. Os tempos
abaixo são amostras diagnósticas aninhadas; não podem ser somados nem convertidos
em fator alcançado. O diagnóstico acrescenta uma consulta de PC antes de cada
execução unitária e contadores; isso altera o custo observado.

## As três passagens recorrentes

Nos 200 ms virtuais, incluindo aquecimento, foram observadas **60.011 chamadas
unitárias**. Quase todas pertencem a três posições, 19.999 chamadas em cada uma:

| PC consultado antes da chamada | Significado no firmware |
|---|---|
| 0x0800012c | PC parado no laço WFI; a chamada aceita a IRQ e executa a primeira instrução do handler |
| 0x08000132 | MOVS curto antes do acesso ao timer |
| 0x08000134 | STR que limpa o estado do timer por MMIO |

O primeiro PC é o estado **antes** da entrada na exceção; não significa que a
instrução de branch naquele endereço foi executada em vez do handler.
Em 0x08000136, o planejador aceita um bloco de nove unidades em cada IRQ.
As outras chamadas unitárias são da inicialização. O fonte e os endereços do
firmware próprio são preservados no pacote de evidência.

Na composição atual, os contadores por processo foram:

| Fase | Chamadas nos 200 ms virtuais |
|---|---:|
| pump | 120.022 |
| liveExecute, futuro e normal | 80.028 |
| liveResolve | 20.017 |
| setIrq | 39.998 |
| queryIdle | 80.015 |
| beforeRun | 140.026 |
| getReg, incluindo a consulta diagnóstica adicional | 120.024 sem tracing |

Nos dois processos sem tracing, as médias amostradas foram aproximadamente
3,40 µs para execute, 1,60 µs para resolve, 0,91 µs para IRQ, 0,38 µs para
getReg, 0,21 µs para queryIdle e 0,41 µs para beforeRun. São populações mistas:
execute inclui tanto checkpoint/bloco futuro quanto passo normal. Não é uma
medição separada do custo de checkpoint ou de cada instrução.

## Experimento combinado no despertar

O driver privado passou a tentar planejamento depois de sair do idle e a
permitir que a origem própria da CPU ainda estivesse antes do instante Core.
Isso tornou alcançável a tentativa que o agendamento anterior não fazia.

Em 0x0800012c, o nativo executou **duas unidades**, parou antes do MMIO e retornou
prepare=-129, mantendo o token para abort. O prefixo foi recusado, restaurado e
o stepping normal continuou. O teste não desabilitou a proteção nativa.
As 60.011 execuções unitárias e os 120.022 pumps permaneceram.

A condição ampliada também aumentou getReg para 180.035, queryIdle para 140.026
e beforeRun para 200.037. Houve somente uma tentativa nativa extra porque o
cache guarda recusas por PC. Portanto, esta alteração isolada não remove trabalho:
ela expõe a barreira e introduz consultas adicionais. Não foi promovida.
O protótipo fica preservado para a combinação seguinte, não como otimização
validada. Antes de medir um novo conjunto, restringir a condição ao despertar,
sem ampliar os pontos de planejamento ordinário desnecessariamente.

## Consequência para a arquitetura

A validação nativa de prefixo compara o estado não normalizado da CPU e do NVIC
com a origem do bloco. A entrada legítima numa IRQ muda SP/estado de exceção/NVIC;
o contrato conservador impede aceitar esse prefixo que atravessou a entrada.
O recibo observado prova a recusa de duas unidades nesse caminho; não inventaria
todos os bytes responsáveis pela recusa, pois o diagnóstico não os instrumentou.

O próximo trabalho deve combinar o despertar com um contrato nativo capaz de
certificar a fronteira **da instrução interrompida antes do MMIO**, preservando
o estado de origem usado pelo rollback. Não basta remover o memcmp: devem ser
provados os efeitos parciais do acesso, a restauração por retaddr, o caso de
acesso dividido/helper, IT/condicionais, stack/NVIC e as mutações legítimas das
instruções anteriores. Manter os controles negativos e comparar snapshot público
completo nas fronteiras, além de RAM/registradores/clock/MMIO.

Em paralelo, medir o custo interno do execute para distinguir captura/validação,
publicação e TCG. Avaliar um caminho sem checkpoint por bloco somente sob uma
reserva real que exclua inputs/observadores anteriores, conservando o caminho
com rollback para janelas não reservadas. Esse caminho é hipótese, não existe
como capacidade certificada, e não pode aceitar uma entrada antecipada sem
materialização causal. Nenhum ganho multiplicativo é contabilizado antes da
medição da composição completa.

Essa direção conserva memória privada/aceita, tracking persistente, recibo
agregado, ingresso versionado, recuperação pré-evento e encerramento no dono.
A análise mostra por que remover apenas consultas não resolve a meta de 3x.
Contrato global preservado: frequências configuradas constantes, 1 segundo real
= 3 virtuais a 3x, modos 1/1,5/2/2,5/3/livre para MCU/FPGA/CLP/áudio/gráficos,
sem perder eventos, amostras ou timestamps. A auditoria integral continua ativa.

## Evidência

[Manifesto](execucao/r10-managed-hot-v1/manifesto.json) e
[arquivo textual](execucao/r10-managed-hot-v1/evidencias.zip): 69 entradas,
SHA-256 `78cb2289d48bcec656cf3f67578bf52e11e4e85b59d59dcd0e963368026c315a`.
Há fontes privados, comandos/logs, estados e recibos. São preservadas a tentativa
de instrumentação que encontrou um marcador de fonte diferente e a primeira
leitura que esperava um único registro TLS. O runner atual aceita somente um
registro com trabalho e verifica que todos os demais estão inteiramente vazios.

Não incluem DLL/OBJ, SDK completo nem logPC.csv. O grafo Main mantém os dois
headers pendentes de memória compartilhada por hash; eles não entram neste
commit. Sem rebuild nativo ou mudança de fontes do Core nesta etapa.

```powershell
python -B engine/integration/qemu-static/build_managed_hot_profile.py --core <main-report> --output <workspace/profile-v2>
python -B engine/integration/qemu-static/test_managed_hot_profile.py --build <workspace/profile-v2/report.json> --campaign <prior-campaign-report> --native <ingress-fast-report> --output <workspace/profile-campaign-v2>
python -B engine/integration/qemu-static/build_managed_wake_probe.py --profile --core <main-report> --output <workspace/wake-profile-v1>
python -B engine/integration/qemu-static/test_managed_hot_profile.py --build <workspace/wake-profile-v1/report.json> --campaign <prior-campaign-report> --native <ingress-fast-report> --output <workspace/wake-campaign-v1>
python -B engine/integration/qemu-static/publish_managed_hot.py --experiment <workspace> --native <ingress-fast-report> --output <new-evidence-directory>
```

Python sem -O, diretórios novos, máximo de dois compiladores ao todo. Não usar
os fatores impressos por esses binários diagnósticos como throughput aceito.
