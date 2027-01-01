# Redução de custo do frame básico em IRQ — R10

Continuação: [reuso da guarda de checkpoint](GUARD_CHECKPOINT_FRAME_R10.md)
chegou a 1,973748x (+1,5003% pareado; seis pares positivos em sete).

O perfil interno apontou empilhamento/desempilhamento como custo relevante.
Esta etapa agrupou as oito palavras do frame básico em RAM contígua e separou
três componentes: caminho original, reuso das permissões MPU, cache da tradução
física e a combinação. No fixture de IRQ100k, a combinação chegou a
**1,941369x**, ganho pareado mediano de **10,2036%** sobre a mesma composição
sem otimizar o frame e **12,0309%** sobre o provedor anterior. É o melhor ganho
medido desde 1,748643x, mas permanece abaixo de 3x.

## O que foi alterado no experimento

O caminho rápido só aceita Cortex-M v7 não seguro, frame básico de 32 bytes,
MPU desabilitada, alinhamento em palavra, ausência de cruzamento de página e
uma região RAM direta/contígua comprovada pela `MemoryRegionCache`. A entrada
usa `get_phys_addr` para a primeira palavra. A variante com reuso de permissão
faz oito consultas; a variante otimizada uma. O cache físico mapeia o bloco de
32 bytes sem copiar para buffer intermediário.

No empilhamento, os mesmos oito valores e sua ordem arquitetural são gravados.
Cada palavra conserva a chamada de checkpoint e a invalidação/dirty de código
individual. No retorno, os oito valores só são copiados aos registradores após
as oito leituras terem sucesso, como já exige o caminho em sequência. Falta de
RAM contígua, falha de tradução, frame maior, segurança M, MPU ativa ou outro
caso desvia para os helpers originais. A otimização usa apenas o callback
privado do dono CPU/MMIO e não alterou o produto.

O escopo reduz o trabalho repetido de tradução e de resolução do endereço
físico; não substitui os oito acessos de RAM por uma cópia opaca. A cache é
criada e destruída em cada entrada/retorno de exceção. Assim, não atravessa
MMIO, manutenção de mapas nem ciclos de vida de regiões.

Continuação: [invalidação agrupada](INVALIDACAO_FRAME_R10.md) elevou o
resultado a 1,961958x (+2,9780% pareado, seis pares positivos de sete).
O handler não executa sobre a pilha/código ativo; SMC segue sem cobertura.

## Ablação pareada

Mesmo executável cliente e mesmo provedor para as cinco opções, em sete pares
com ordem rotacionada. Cada janela mede **1 s virtual**, após 100 ms virtuais
de aquecimento. Snapshot/tracing ficam fora das 35 janelas de velocidade.

| Variante | Mediana do fator | Razão pareada para a anterior |
|---|---:|---:|
| Provedor anterior, MMIO possuído | 1,735839x | — |
| Mesmo candidato, caminho de frame original | 1,761383x | 1,013969 sobre provedor anterior |
| Reuso da permissão por bloco | 1,820064x | 1,030664 sobre frame original |
| Cache de tradução/endereço físico | 1,806178x | 1,026319 sobre frame original |
| Permissão + cache físico | **1,941369x** | **1,102036 sobre frame original** |

A combinação superou a variante de permissão por 1,064949 e o cache físico por
1,073775. Os sete pares combinação/frame original foram positivos, entre
1,021236 e 1,231629. O resultado é específico do host/carga testados. O
experimento tem sete pares; repetições em outra CPU e outros perfis de exceção
continuam necessários.

## Integridade observada

Passaram dez execuções funcionais com estado completo e trace: cinco opções
no firmware IRQ100k e cinco em laço ocupado. Cada estado comparou ao Core,
incluindo RAM integral, registradores, relógio, snapshot e sequência/timestamps
de MMIO. As variantes rápidas registraram 109.999 pushes e pops por janela
medida, 1.759.984 palavras e zero fallback. A API nativa conservou os exports
anteriores.

Passaram **48 processos** de regressão do corpus vivo com o novo provedor.
O BusFault real está coberto pelo experimento persistente anterior, que usa
fallback porque a API de frame deste fixture só habilita otimização após
configuração explícita; não declarar esse teste como cobertura de fault do
frame rápido.

Os builds antigos de preparação foram preservados. A primeira seleção do
bloco de writes não capturou o formato completo das linhas; a seleção foi
restrita à primeira palavra. Depois faltou um include de API no modo dependência.
As fontes finais foram regeneradas e as três variantes passaram build e
comparação funcional.

## Condições ainda sem prova

O fixture deixa MPU desabilitada e executa o handler fora da própria RAM de
stack. Portanto, os controles `skip-mpu` e `skip-dirty` são ablações compiladas,
mas **não** demonstram detecção de MPU ativa ou autoinvalidação de código. O
manifesto marca essa falta explicitamente. Não promover enquanto esses casos
negativos não forem exercitados.

Também faltam falhas no meio de frame dividido entre regiões, ROM/flash,
permissões diferentes por palavra, mapeamento concorrente, checkpoint/frame
ativo, lazy FPU e frames estendidos, Secure/TrustZone e MPU configurada. O
fallback permanece obrigatório para esses casos. A consulta de permissões
única não pode ser generalizada se o mapa puder mudar durante a sequência.

Esta técnica é específica de exceção Cortex-M; não transplantar o bloco de
stack para FPGA/CLP. O padrão geral de medir tradução/permissões pode sugerir
otimizações para DMA e acessos vetoriais somente com seus próprios contratos.
O catálogo G12 mantém o que foi medido e o que segue sem cobertura.

IRQ100k ainda não alcança 3x; faltam aproximadamente 1,55 vez o throughput da
composição testada para a meta nominal. Frequências continuam inalteradas. O
fator global ainda deve preservar os instantes virtuais de IRQ, DMA, áudio,
gráficos e amostras. Suporte às demais plataformas, integração Scheduler com
reserva/recuperação, lifecycle/soak/RSS e distribuição continuam no objetivo
integral ativo.

## Evidência

[Manifesto](execucao/r10-frame-irq-v2/manifesto.json) e
[pacote textual](execucao/r10-frame-irq-v2/evidencias.zip), 496 entradas.
SHA-256 `74c09a30de26db8a23093f389d7caf3e32aceb54e9380909f43f0c56d8d7bfdd`.
Fonte `source-v3`, provedor `native-v3`, cliente `client-v1`, campanha
`campaign-v1`, regressões `regression-v1`. O pacote preserva relatórios/logs,
fontes próprios e RAM em hex; sem DLL/OBJ ou SDK.
