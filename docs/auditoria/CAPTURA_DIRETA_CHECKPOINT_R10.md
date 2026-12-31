# Captura direta e restauração seletiva do checkpoint

Esta etapa implementa uma redução de custo necessária para o coordenador
por fronteiras do [plano IRQ 3x](PLANO_IRQ_3X.md). O contrato continua sendo
um segundo real para três segundos virtuais, com frequências configuradas
preservadas. Ainda não foi demonstrado IRQ100k a 3x.

## Gargalo e mudança

O checkpoint anterior serializava o estado público completo e imediatamente
decodificava esse mesmo blob para obter um plano de restauração. Cada prefixo
curto repetia esse trabalho. O rollback também descartava todas as traduções
TCG, incluindo o firmware imutável, obrigando sua recompilação.

A captura direta preenche o plano privado nos donos de CPU, NVIC, SysTick e
ptimer. Mantém validações conservadoras e usa o caminho serializado como
fallback. O save/load público e seu formato permanecem compatíveis. A
variante diagnóstica produz ambos os planos e compara campos semânticos,
sem comparar padding ou buffers de serialização.

O rollback restaura a RAM e invalida traduções das páginas de código
afetadas, usando endereços de RAMBlock do TCG. Examina todas as vistas que
compartilham o backing, inclusive aliases executáveis somente de leitura.
O predicado existente `DIRTY_MEMORY_CODE` evita invalidar páginas sem código
protegido. O flush de TLB e a reconstrução das flags arquiteturais continuam;
load público ainda faz flush global de TB. O pedido concorrente de saída é
preservado pelo checkpoint.

## Resultado medido

Sete pares alternados por modo e quantum, 168 janelas sem instrumentação,
afinidade CPU4 restaurada, aquecimento de 1.024 e janela de 8.192 unidades,
clock racional de 16 MHz. Nenhuma compilação ou profiling concorreu com as
janelas medidas. Comparação com o provedor completo v9, no mesmo cliente
ligado ao grafo do Main. Estes são custos de um loop isolado com 128 KiB de
RAM, não fatores de velocidade do sistema ou resultados de IRQ100k.

| Operação, quantum 16 | Mediana candidata por bloco | Mediana da razão referência/candidato |
|---|---:|---:|
| Capturar e aceitar | 10,55 µs | 1,749 |
| Truncar prefixo | 11,32 µs | 1,739 |
| Abortar e reexecutar | 24,94 µs | 4,965 |
| Checkpoint pela API do Core | 11,54 µs | 1,730 |

Com quantums 64 e 256, o replay ficou em 25,94 e 30,93 µs, com razões
4,796 e 4,122. A mediana usa razões pareadas, não a divisão de medianas.
A captura direta sozinha deu cerca de 1,7–1,8 de razão na captura, mas pouco
ganho no replay. Remover o flush global desnecessário foi decisivo: uma
variante intermediária chegou a cerca de 54,57 µs; filtrar pelas páginas de
código reduziu o replay para 24,94 µs. As variantes intermediárias não são
medição da composição final nem uma soma de ganhos.

## Verificação e limites

A campanha final passou 285 processos funcionais e dois controles negativos.
Comparou RAM integral, 17 registradores e campos de clock nos loops e
prefixos; exercitou abort/commit, geração/thread/reentrada da API, helpers,
transições de exceção, instruções largas e aliases de memória. Testes de
código automodificado cobrem alias executável somente de leitura e instrução
atravessando a página TCG de 1 KiB, em 12, 16 e 168 MHz.

A variante diagnóstica conferiu os planos reais e 32 estados sintéticos
aceitos/16 recusados, sem alterar o blob público vivo. Corromper R7 foi
detectado. Omitir todas as invalidações seletivas foi detectado ao executar
código obsoleto após rollback. Um controle inicial que omitia somente a
vista sem cópia própria não foi detectado: ele não conta como controle
negativo aprovado e não permite concluir como o TCG canonicalizou aquele
alias. As tentativas e logs permanecem preservados no workspace.

Os fontes foram integrados em `engine/cpu/tcg`. O Main foi reconstruído com
seu grafo completo. Esse grafo inclui dois headers pendentes de memórias
gerenciadas, arquivados como inputs da medição; esta comparação não é um
benchmark direto do HEAD anterior sem essas mudanças.

O perfil fechado v10 acrescenta 12 deltas, seis arquivos novos e 47 payloads
totais sobre a cadeia v9. O SHA do perfil é
`fdcd008908d45ff43a0528bbe89f9edd0cf5259f24dc3518c32598023c77280c`.
Cinco controles de integridade recusaram manifesto não revisado, delta
alterado, perfil ancestral alterado, delta ausente e adição que encobria
arquivo existente. O bundle verificado possui 1.755 arquivos e não inclui
SDK nem fontes de configuração. Isso não encerra distribuição/licenciamento.

A reconstrução v10 compilou todas as 722 unidades, sem reutilizar objetos
nativos, com dois jobs no máximo e diretórios novos com espaços no nome.
O DLL resultante tem SHA-256
`e0b4d328d31ba56decb380fd8c6b43f69e0da531bbf7087d325837e42ff2df47`.
Os 12 payloads desta etapa são idênticos aos fontes canônicos do produto.
Esse provedor preservou os 205 exports, imports e recursos PE da referência,
sem marcadores diagnósticos no binário normal. Passou outros 285 processos
funcionais, com os mesmos dois controles negativos. Os quatro objetos dos
clientes foram reutilizados por closure/flags e ligados novamente ao Main
atual; não houve nova medição de throughput nessa repetição funcional.

## Próxima decisão arquitetural

A RAM ainda é copiada integralmente em cada captura. Cerca de 11,5 µs por
bloco já excedem os 3,33 µs reais disponíveis por IRQ a 100 kHz e fator 3x,
antes de executar o firmware e periféricos. Portanto, não promover grants
maiores com a suposição de que este ganho local resolve o objetivo.

O próximo experimento deve registrar as páginas realmente escritas antes
do primeiro efeito, deduplicar aliases por backing e restaurar somente o
necessário. Precisa cobrir stores do TCG e escrita por helpers de exceção,
provar rearme de TLB/dirty bits, limites de regiões e falha de alocação antes
dos efeitos. O coordenador nativo deve resolver o prefixo antes de IRQ,
DMA, solver ou observador consumir estado; não pode expor RAM futura nem
perder amostras para mostrar velocidade.

O último fator IRQ privado continua sendo aproximadamente 0,357x na etapa
anterior. Faltam integrar o coordenador, medir IRQ100k com equivalência
causal e atender os gates globais: velocidades/FPGA/CLP/áudio/gráficos,
sete plataformas, fidelidade, lifecycle/soak/RSS e SDK/fontes/notices/CI.
A auditoria e a meta permanecem abertas.

## Reprodução

Os scripts exigem recibos íntegros, diretórios de saída novos e Python sem
`-O`. A preparação privada parte do v9 completo; a fonte canônica dos seis
helpers agora fica no produto. As receitas preservam comandos, flags,
closure e hashes de objetos. Reutilização privada não substitui o rebuild
completo do pacote.

```powershell
python -B engine/integration/qemu-static/prepare_direct_checkpoint.py --native <v9-report> --output <source-novo>
python -B engine/integration/qemu-static/build_private_native.py --native <v9-report> --plan <source-novo/plan.json> --output <native-novo>
python -B engine/integration/qemu-static/test_direct_checkpoint.py --clients <clients-report> --native <native-report> --base <v9-report> --descriptor <descriptor> --fast-native <bitmap-report> --selective-mutant <bitmap-report> --output <campanha-nova>
python -B <bundle/rebuild.py> build --bundle <bundle> --sdk-root <sdk> --generator-python <python> --configuration-source-root <config-fontes> --configuration-sdk-root <config-sdk> --configuration-python <config-python> --configuration-work-root <config-nova> --output <native-novo> --jobs 2
python -B engine/integration/qemu-static/accept_rebuilt_direct_checkpoint.py --experiment <workspace-da-etapa> --base <v9-report> --descriptor <descriptor>
python -B engine/integration/qemu-static/publish_direct_checkpoint.py --experiment <workspace-da-etapa> --output <publicacao-nova>
```

O publicador confere hashes dos artefatos, recalcula pares/medianas, exige
replay funcional no provedor reconstruído e publica texto, receitas, deltas,
logs próprios e RAM hexadecimal. Exclui DLL/OBJ, corpos de SDK, saída de
compiladores e telemetria do PC. O bundle completo depende de fontes e SDK
externos identificados nos recibos; o ZIP de evidências não os substitui.

[Manifesto verificado](execucao/r10-direct-checkpoint-v1/manifesto.json) e
[evidências textuais](execucao/r10-direct-checkpoint-v1/evidencias.zip):
1.844 entradas, ZIP SHA-256
`07085cc46cbb60662e9793d235bd36a6d2f914a7e3fa32125907908c3515e707`.
Incluem os dois conjuntos de 285 processos, as 168 janelas originais,
recibos completos do rebuild/Main/clientes, fontes próprios, cadeia de
updates e RAM hexadecimal. O coletor do PC permaneceu ativo; seus dados
ficam privados.
