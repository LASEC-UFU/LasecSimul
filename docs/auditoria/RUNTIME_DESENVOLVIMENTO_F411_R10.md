# Core oficial e runtime ARM v7 no desenvolvimento local

Esta etapa integra a [captura numérica v7](CAPTURA_NUMERICA_CPU_R10.md)
ao executável oficial do Core e ao fluxo IPC/editor já ensaiado para
STM32F411. O resultado é uma instalação local de desenvolvimento,
versionada e validada fora das pastas temporárias de compilação.

## Artefatos locais

A pasta `build/lqemu-dev/f411-main-v7-d00ba35aa` contém:

| Arquivo | SHA-256 |
|---|---|
| `lasecsimul-core.exe` | `4de1ee5d60e693d175b93348a41f739566c16918bee543de0a5e241e27f9896b` |
| `lqemu-cpu-arm.dll` | `88bd490715d66df75213bd0481388791dc3a39de055dfb27060ac16e1ad5ac8f` |
| `runtime.json` | `81f968c15d2990a6b4888be73b817dc6660f64bc01cc1718351188af7dacf9fd` |

A DLL é exatamente a reconstrução Native v7 de 722 unidades novas,
verificada na etapa anterior. O Main foi recomposto pelo alvo oficial
`lasecsimul-core`, usando cópia isolada de cache de desenvolvimento e
um compilador. Não é build limpo de CI. Não se recompilou o Native
novamente nesta etapa.

O fechamento de imports PE encontrou apenas dependências do Windows
fora dos dois binários colocados na pasta, incluindo os runtimes MSVC
disponíveis em System32 nesta máquina. Portanto não há necessidade do
SDK no PATH de execução; continuam existindo requisitos de runtime do
Windows. Isso não certifica execução em outra instalação do sistema.

A seleção existente do provedor F411 usa a configuração de máquina
`lasecsimul.lqemu.stm32f411ProviderPath`. O caminho local validado é
`C:\SourceCode\LasecSimul\build\lqemu-dev\f411-main-v7-d00ba35aa\lqemu-cpu-arm.dll`.
O projeto portátil não inclui esse caminho. Esta campanha usou a
superfície de configuração simulada do teste; não alterou configurações
globais nem demonstrou abertura manual na interface real do VS Code.

## Validação da composição

Primeiro o Main recomposto executou com a DLL em uma pasta local própria.
Depois os mesmos bytes de Main/DLL foram colocados juntos na pasta
versionada acima e o teste foi repetido. Em ambas as disposições o PATH
dos processos ficou limitado à pasta do provedor, System32 e Windows.

Em **cada disposição** passaram sete processos positivos e um controle
negativo: Livre (`0`), 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e troca de fator.
A disposição final passou **28 épocas**, com dois históricos HAL por
processo positivo, totalizando **8.414 linhas digitais** e **8.414 linhas
analógicas por canal**. A soma das duas disposições é 56 épocas; não são
56 épocas distintas do layout final.

O teste usa Main/IPC reais e superfície VS Code simulada. Reutiliza o
JavaScript compilado anteriormente, conferindo todos os inputs e outputs
da compilação TypeScript. Compara integralmente os objetos JSON de
históricos com a referência aceita, incluindo hashes das capturas,
contagens, gerações e transições em 40.000, 3.040.000, 6.040.000 e
8.040.000 ns. O teste original verifica as 601 amostras por histórico,
os oito canais digitais, quatro canais analógicos, timestamps, tensões
e ausência de perdas/sobrescritas. Os binários das capturas não são
incluídos nesta publicação; seus hashes constam dos históricos.

O controle negativo substitui o firmware HAL por GPIO e exige a falha
do teste antes da publicação de histórico. Os positivos confirmam
encerramento limpo. O smoke anterior da DLL também observou a drenagem
de callbacks RCU e término da thread, sem quarentena.

## Evidência publicada

O [manifesto](execucao/r10-f411-runtime-dev/manifesto.json) acompanha
`evidencia-texto.zip`, com **59 entradas textuais**: cinco recibos da
campanha, logs de build/imports/execução, manifests, históricos aceitos,
referências e fontes próprios selecionados. SHA-256 do ZIP:
`f71f8bc8d4ec5d6ae4248074b2f998dcd4c8bb0daa23ce2fa98de6e9d8d1cb30`.

O publicador confere inputs, artefatos e arquivos protegidos dos recibos,
liga os recibos entre si e verifica a igualdade dos bytes antes/depois
da cópia. O leitor independente verifica o ZIP como dados, sem carregar
DLL ou executar código contido nele. Dois controles alteram um hash
analógico e uma contagem digital, atualizando o histórico e seu recibo,
além dos fingerprints do ZIP. Ambos são recusados por divergirem da
referência; o [recibo dos controles](execucao/r10-f411-runtime-dev/verificacao-evidencia.json)
e o teste correspondente acompanham esta entrega.

Para verificar os dados publicados, na raiz do checkout:

```powershell
python -B engine/integration/qemu-static/verify_development_arm_evidence.py docs/auditoria/execucao/r10-f411-runtime-dev
```

Os executáveis/DLLs permanecem em `build/`, fora do Git. Não foram
publicados corpos do SDK, configurações da máquina ou telemetria do PC.

## Ganho e gates restantes

O ganho desta etapa é tornar a DLL reconstruída utilizável pela composição
oficial de desenvolvimento, com igualdade funcional dos históricos e
sem o SDK no PATH. As otimizações de checkpoint anteriores sobrevivem
à integração; esta campanha não mede seu efeito sobre throughput.

Não há nova medição de IRQ a 100 kHz. O último resultado da composição
contínua atual permanece aproximadamente **0,28–0,29x**, com grants
unitários. A regressão e a reserva temporal segura continuam pendentes.
Selecionar fatores no teste não prova atingir 3,00x em tempo de parede.

Continuam abertos a validação em máquina limpa/CI, licenças e fontes
correspondentes da distribuição completa, instalação pelo produto,
interface real, soak/RSS, corpus e todas as plataformas previstas na
auditoria. Fatores e Livre para FPGA, CLP, áudio e gráficos mantêm o
contrato global de tempo virtual e preservação dos dados; esta evidência
STM32F411 não encerra esses gates nem a meta completa.
