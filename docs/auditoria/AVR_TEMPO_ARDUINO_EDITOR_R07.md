# Tempo Arduino e gráficos AVR no editor — R07/R09 parcial

O corpus agora inclui um sketch comum para Uno e Leonardo, com `setup` e
`loop`, compilado contra o ArduinoCore-avr 1.8.8 original, commit
`86df345b3cf46754a5db38fb983ec2808ce31303`. Usa o CRT, `main`, `init` e,
no Leonardo, os objetos USB do SDK. Não há `main` substituto nem escrita
de variáveis da SRAM pelo host. O código próprio está em
`engine/tests/fixtures/avr_arduino_clock.cpp`.

O sketch alterna LED_BUILTIN seis vezes, com atrasos de 2 e 3 ms.
Confere `micros` e `millis` antes/depois de cada `delay`; se os intervalos
forem incompatíveis, fixa a saída em alto e para a sequência. Isso torna
a falha visível no circuito. As variáveis de resultados são publicadas
pelo guest, mas esta rota IPC **não as lê diretamente**: a evidência é o
firmware identificado, sua sequência elétrica e os históricos observados.

## Instruções necessárias

O primeiro ensaio paginado encontrou `ENOTSUP` no ciclo 32.839. Um probe
independente, com Timer0/IRQ e sem injeção de SRAM, confirmou PC de byte
928 e opcode `0x9fc8`, MUL. O código gerado usa multiplicação no cálculo
dos limites temporais do sketch; o SDK e o ELF não foram contornados.

O interpretador passa a executar **MUL, MULS, MULSU, FMUL, FMULS e FMULSU**.
São duas unidades de ciclo, resultado em R1:R0 e alteração somente de Z/C.
Nos fracionários, C vem do produto anterior ao deslocamento. Os operandos
são lidos antes de escrever R1:R0, inclusive quando se sobrepõem ao destino.
SREG restante, SRAM, SP e efeitos de I/O são preservados. IRQ é admitida
após a instrução; orçamento curto e overflow recusam sem mutação.
Referência: [manual AVR da Microchip, seções MUL/MULS/MULSU e FMUL/FMULS/FMULSU](https://www.microchip.com/content/dam/mchp/documents/MCU08/ProductDocuments/ReferenceManuals/AVR-InstructionSet-Manual-DS40002198.pdf).

O oráculo independente cobre **3.538.944 casos por compilador**: todos
os pares de bytes nas seis variantes e nos dois perfis, encodings e
aliases de registradores, todos os estados SREG nos casos de registradores,
wrap de PC, budget, overflow e IRQ. Passaram GCC e MSVC com warnings como
erros. Dez mutantes foram detectados: custo incorreto, sinal perdido,
carry após shift, shift omitido e SREG indevidamente apagado, em ambos os
compiladores. Passaram ainda **88/88 testes Engine em cada compilador**.

## Caminho de produto e retenção

Foi reconstruído o **executável principal oficial do Core**, sem trocar a
instalação. A primeira composição executou 86 passos de build do main; após a
mudança no interpretador/header, uma cópia nova do cache executou cinco
passos, incluindo compilação e link. São builds incrementais isolados,
com fontes e artefatos conferidos, sem alegação de build limpo independente.
Cada build usa um job; houve no máximo dois compiladores simultâneos.

O teste utiliza CoreProcess/CoreClient reais, inserção/seleção de firmware,
serializer, projeto movido para pasta com espaços, início pausado, cache
por execução e Stop/Start. Somente a moldura VS Code é simulada. A carga
vai pela função real da extensão; preparar duas vezes na mesma execução
não recarrega a CPU. O reinício exige identidade nova e geração crescente.

LED_BUILTIN chega a PB5 no Uno e PC7 no Leonardo. A saída alimenta resistor
de 1 kΩ, analisador lógico e osciloscópio; os outros canais estão no terra.
O nível alto nominal carregado é `5 × 1000/1040 V`, tolerância de 10 µV.

A janela é de **0 a 25 ms, em passos de 20 µs: 1.251 linhas**. Ela excede
as 1.024 posições do ring nativo do analisador lógico. O primeiro ensaio
tentava esperar o fim sem ACK e ficou corretamente retido. O ensaio aceito
usa as classes de produção `ElectricalHistorySubscription`,
`ElectricalHistoryFlow` e `ElectricalHistoryBuffer`, com páginas de até
512 linhas e confirmação após armazenamento.

Na primeira época de cada processo, o consumidor é deliberadamente
retido até o limite: o tempo virtual estabilizou em **20,46 ms**. Depois
os recibos liberam o avanço até a janela final. O ring reutiliza posições
já confirmadas, por isso seu contador `overwritten` pode ser positivo;
isso não é perda de dados não consumidos. As sequências recebidas não
têm lacunas, e o buffer da extensão conserva todas as 1.251 linhas.
Na segunda época, o consumo ocorre desde o início. As amostras coincidem
nos dois modos de entrega. Stop drena a cauda pelo fluxo de produção e
conserva o prefixo já armazenado.

## Resultados

Passaram **16 processos positivos / 32 épocas**: os dois chips nos seis
fatores 1; 1,5; 2; 2,5; 3; Livre, mais troca de 1 para 3 durante a execução,
com provedor MSVC. Dois processos adicionais dentro desses 16 usam provedor
GCC, um por chip. O host é o main MSVC reconstruído. Não se alega main GCC.
Os dois firmwares negativos carregam e executam, mas omitem `delay`; foram
recusados pela ausência das seis bordas esperadas, sem relatório positivo.

Foram comparadas **40.032 linhas digitais** e **40.032 linhas por canal
analógico**, em quatro canais. A comparação inclui timestamps, valores,
ordem, prefixo completo e bordas; páginas podem ter divisões diferentes.
Os hashes se referem ao **payload decodificado do prefixo**, sem IDs de
execução ou limites das páginas. São idênticos entre fatores e reinícios
para cada chip. Python também verifica as amostras publicadas, a grade,
os canais aterrados, a relação analógico/digital, páginas/recibos e retenção.

| Chip | Bordas amostradas, ms | SHA-256 digital |
|---|---|---|
| Uno | 0,04; 2,08; 5,10; 7,14; 10,16; 12,18 | `dd7568225b259f58c616c7e86662d364b995885960bb63cc2a3a466c2bcdca9c` |
| Leonardo | 6,12; 8,16; 11,20; 13,22; 16,24; 18,28 | `c1f90101f8b620a5ef728c700354357a24639fee03841724a1d566b2d3ff2ea1` |

Os intervalos incluem overhead do sketch/framework e resolução de 20 µs.
O início posterior do Leonardo inclui PLL/USB nominal e espera do SDK.
Não se certifica precisão de borda em silício. A duração total de execução
pode ultrapassar 25 ms; as linhas posteriores não participam da igualdade
do prefixo publicada aqui.

[Manifesto e evidência](execucao/r07-avr-clock-editor/manifesto.json):
**78 entradas textuais**, incluindo as amostras observadas, fontes próprios,
comandos e logs funcionais. ZIP SHA-256
`a452ad8eb2934bdde46bf4716f8e80a4e62d8da5389f530c961338fe4b74e84a`.
Excluídos binários, corpos de fontes SDK e telemetria do PC. As tentativas
de caminho curto/longo, espera sem consumo e opcode ausente não contam
como aceite; permanecem separadas da campanha final.

## Reprodução e gates restantes

Os runners em `engine/integration/qemu-static` são:

- `build_avr_arduino.py --sdk REPO_SDK --sketch engine/tests/fixtures/avr_arduino_clock.cpp --symbol-prefix clock --output NOVA`: preserva o SDK; `--define LQ_AVR_CLOCK_NO_DELAY` gera somente o controle negativo.
- `build_avr_multiply.py --reference RELATORIO_USB --output NOVA`: reconstrói os dois provedores e executa o Engine.
- `build_avr_clock_editor.py --reference RELATORIO_USB --output NOVA`: compila o main atual; `--cache-root CACHE` aceita cópia de desenvolvimento.
- `compile_avr_clock_editor.py --output NOVA`: compila TypeScript com `noEmitOnError`, sem reutilizar JS antigo.
- `test_avr_multiply_controls.py --output NOVA`: positivos e mutantes com GCC/MSVC.
- `test_avr_clock_editor.py --core RELATORIO_MAIN --native RELATORIO_ENGINE --firmware RELATORIO_SKETCH --negative RELATORIO_NEGATIVO --client RECIBO_TSC --output NOVA`: executa a matriz completa; `--smoke` serve apenas ao diagnóstico.

Os comandos exatos e hashes estão nos relatórios. Ainda são necessárias
as toolchains e dependências identificadas; este pacote não provisiona uma
máquina limpa nem encerra R02. Não houve benchmark ou prova de taxa
sustentada. USB enumerado, bootloader/fuses, corpus/ISA/periféricos e
fidelidade completos, outras plataformas, IRQ100k, áudio/FPGA/CLP mistos,
lifecycle global, soak/RSS e distribuição/notices/CI continuam com gates
próprios. A meta integral da auditoria permanece ativa.
