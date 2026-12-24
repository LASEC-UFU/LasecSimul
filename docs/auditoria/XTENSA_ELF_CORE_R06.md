# ELF direto Xtensa no Core — R06

O carregador real do Core reconhece ELF32 estático little-endian Xtensa
(`EM_XTENSA=94`) para os perfis finitos `esp32-lx6`/`xtensa-lx6` e
`esp32s3-lx7`/`xtensa-lx7`. O descritor CPU v3 exige frequência de 1 a
240 MHz, 26 entradas externas e zero bits de prioridade NVIC. Isso valida
metadados da CPU; os mapas reduzidos dos ensaios não são descritores de
placas ou uma certificação do mapa completo dos chips.

O ponto de entrada é conservado integralmente, inclusive o bit zero:
Xtensa admite PC ímpar. Ele deve pertencer a bytes efetivamente carregados
de um segmento executável, fora do preenchimento BSS. Segmentos executáveis
exigem LMA igual a VMA. Raw/SPI, ROM boot e tradução Flash-MMU permanecem
recusados nesse perfil. ARM conserva vetores e AVR conserva seu reset.
As verificações existentes de limites, permissões, sobreposições, aliases
e orçamento de memória continuam aplicáveis.

`CheckedFirmware::entryPoint` é opcional e reservado a esse perfil direto.
O componente valida o endereço antes de criar a sessão e programa o PC,
registrador GDB zero, depois do reset. O firmware precisa configurar PS e
CPENABLE; o host não altera esses registradores para facilitar o ensaio.
O roteamento de sessão pede explicitamente `tcg-xtensa`. Uma DLL que só
oferece `tcg-arm` deve ser recusada antes da criação da CPU.

## Evidência funcional

- Carregador Core compilado com GCC e MSVC: 87 casos por compilador,
  12 aceitos e 75 recusados. Os quatro planos LX6/LX7 × entrada par/ímpar
  têm bytes idênticos entre compiladores. Os negativos verificam também
  a mensagem esperada, para não aceitar uma recusa por motivo alheio.
- Oito processos no TCG nativo: os quatro planos em núcleo selecionado
  0 ou 1. Todos preservam PC exato, incrementam a assinatura de
  `0x11223344` para `0x11223345`, leem BSS inicialmente zero e escrevem 42.
  São 15 instruções no LX6 e 16 no LX7, incluindo instrução TIE no S3,
  até WAITI. PS parte de `0x1f`, valor do reset nativo.
- A regressão portátil ARM/AVR passa com GCC/MSVC: 20 controles negativos,
  38.912 execuções CRT e 38.912 de lógica, 152 GPIO, 112 do Scheduler
  planejado e 42 regressões host ARM, segundo o manifesto da campanha.
- O Core completo, em cópia isolada, passa 60 épocas GPIO AVR, 32 IPC,
  264 Timer0, 60 relógio, 60 lógica, 56 captura de áudio e 12 casos ARM.
  Dos 80 objetos comuns copiados, 76 permaneceram idênticos; os demais
  foram reconstruídos por dependências alteradas.
- Uma cópia suplementar do build completo passou os mesmos 87 casos de
  loader e conservou os quatro planos. O cliente de sessão ARM passou
  com a DLL nativa atual. Os dois clientes Xtensa passaram preflight,
  recusaram entrada ausente/fora do mapa e recusaram a tabela somente ARM,
  com zero callbacks. Essa cópia conservou 79 dos 80 objetos comuns.

O cliente adicional não fazia parte dos nove alvos da campanha principal.
Duas compilações desse cliente foram rejeitadas por construção incorreta
do Scheduler; a versão aceita fornece capacidade e callback booleano.
O manifesto suplementar registra a diferença desse cliente em relação à
fotografia principal e verifica todos os fontes de produção inalterados.
O cliente ARM também foi normalizado de CRLF para LF antes da repetição;
o helper exige igualdade exata ao reconstituir os bytes CRLF anteriores.
Os logs rejeitados são diagnóstico, fora dos números de aceite.

A regressão do fixture nativo atualizado também passou 12 processos com
retirada terminal e seis controles negativos, preservando os 698 arquivos
da referência. Quatro processos de placas legadas e seus seis controles
negativos também passaram com o fixture atualizado.
O perfil de ELF direto e o perfil de retirada são executados
separadamente; não há aceite de encerramento do firmware ELF pelo Core.

## Reprodução

As campanhas exigem toolchains e referências nativas vinculadas pelos hashes
dos manifestos. Elas não são um build de distribuição em checkout limpo.
Todos os destinos abaixo devem ser pastas novas; no Core são usados no máximo
dois jobs de compilação e referências aceitas são copiadas antes de configurar.

```powershell
python engine/integration/qemu-static/test_xtensa_loader.py --toolchain <xtensa-bin> --output <cold-novo>
python engine/integration/qemu-static/test_tcg_xtensa_run.py --build build/qemu/windows/out --toolchain <xtensa-bin> --owned-core --firmware-manifest <cold-novo>/report.json --output <tcg-novo>
python engine/integration/qemu-static/test_xtensa_core_bridge.py --core-manifest <core-aceito>/report.json --cold-manifest <cold-novo>/report.json --native-manifest <arm-nativo>/build/report.json --output <core-suplementar-novo>
```

O helper suplementar só admite diferença no cliente adicional que recompila
e a normalização comprovada dos finais de linha do cliente ARM, também
recompilado. `--warm-build` pode copiar uma campanha suplementar da mesma
referência Core, validando seus recibos e preservando hashes dos objetos.
Todo build usado como referência permanece sem alteração.

Os planos `.lqplan` são um transporte de teste entre o carregador Core e
o fixture nativo, não um formato de firmware público. O TCG executa os
bytes produzidos pelo carregador real; o ensaio não substitui o provedor
checked por um stub nem afirma que a sessão Xtensa completa já funciona.

Manifestos, comandos, hashes e logs de texto ficam em
[execucao/r06-xtensa-elf-core/manifesto.json](execucao/r06-xtensa-elf-core/manifesto.json).
ELFs, binários de planos, DLLs e logs privados do computador não são publicados.

## Limites e próximo gate

Etapa posterior: o [dono direto](XTENSA_DONO_DIRETO_R06.md) já ensaia o TCG
e MMIO na thread chamadora, sem RR próprio. Ainda falta compor esse dono
com o bootstrap, mapas e a tabela checked usados pelo Core.

Falta o provedor checked Xtensa com runtime proprietário compatível com
callbacks MMIO na thread do Core. Ainda faltam sessão/Scheduler completos,
boot ESP-IDF/ROM/Flash, periféricos, execução simultânea dos dois núcleos,
rollback parcial e reinício/unload global. A contagem observada é de
instruções/icount, sem certificação de ciclos físicos ou ganho de desempenho.
Esta etapa não resolve IRQ100k nem a capacidade sustentada nos fatores
1,00x a 3,00x/Livre de MCU, FPGA, CLP, gráficos e áudio. A meta integral da
auditoria permanece ativa.
