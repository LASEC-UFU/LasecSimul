# R08: PMC e PIO do SAM3X8E no circuito do Core

Continuação aceita: [startup SAM/CMSIS publicado](SAM3X_SDK_STARTUP_R08.md).
Este registro conserva os resultados do firmware próprio da primeira etapa.

Continuação do [perfil Cortex-M3 e armazenamento](SAM3X_CORE_R08.md).
O novo `sam3x8e-pio-clock.xml` acrescenta PMC, quatro portas PIO,
configuração de wait states nas duas Flash e desativação do watchdog.
São modelos próprios C11 e um adaptador específico SAM, sem reutilizar
registradores STM32 e sem acrescentar bibliotecas externas.

## Contrato implementado

O perfil começa em RC nominal de 4 MHz. O cristal externo é de 12 MHz e
o RC lento nominal de 32 kHz. MOR, PLLAR e MCKR controlam as fontes,
prescaler e prontidão; PCER/PCDR habilitam a amostragem das portas A–D.
Os eventos de prontidão produzem IRQ5, com máscara IER/IDR. A troca do
clock passa por prepare/finish: o estado candidato só se torna visível
após sucesso da API nativa. Recusa mantém o estado publicado anterior.
Os wait states de ambos os bancos são verificados antes da troca.
Essa verificação não acrescenta latências físicas de busca na Flash;
os contadores continuam usando as unidades do backend experimental.

PIO implementa PER/PSR, direção, SODR/CODR, escrita ODSR mascarada por
OWSR, pull-up, multidrive, leitura do nível elétrico em PDSR, interrupção
em ambas as bordas ou borda/nível selecionado, ISR com limpeza na leitura
e proteção de escrita. Cada porta possui sua IRQ, de 11 a 14. A máscara
IMR afeta a linha de interrupção, não o registro da ocorrência em ISR.
Sem clock da porta, PDSR e detecção congelam; os controles de saída
continuam assíncronos. A leitura do latch de saída não substitui o
resultado do circuito elétrico.

São expostos 103 nomes lógicos PA/PB/PC/PD; PC0/ERASE fica reservado até
existir o controle MATRIX correspondente. PB28–31 começam fora do
controle PIO. A alimentação nominal é 3,3 V, com resistência de saída
46 Ω e pull-up 100 kΩ. Esses parâmetros não certificam a curva elétrica
de um encapsulamento ou uma placa. O observador opcional registra apenas
acessos e clocks; não interfere no backend nem armazena logs por padrão.

Referência primária: [SAM3X/SAM3A, Rev. C, capítulos 6, 18, 27, 28 e 31](https://ww1.microchip.com/downloads/en/devicedoc/atmel-11057-32-bit-cortex-m3-microcontroller-sam3x-sam3a_datasheet.pdf),
SHA256 `aafc34e215ce68afaf21d2c20ed5f886e4dc2ad9c4b776b233275c28546ff5a6`.
Não foi incorporado o PDF nem código de SDK ao produto. O texto de SR
sobre MOSCSELS na p.555 diverge da descrição funcional e do protocolo
de inicialização publicado; o perfil usa a indicação de seleção concluída
compatível com a descrição funcional e o startup SAM. Isso não aprova
todos os estados físicos do oscilador.

## Falhas encontradas na integração

1. O Core exigia 16 MHz na inicialização de qualquer adaptador com clock
   dinâmico. A validação agora compara a frequência nativa com o reset
   declarado no descritor, preservando a verificação de igualdade.
2. Uma confirmação de clock/status realizada após planejar o idle podia
   produzir IRQ e esperar até mais 1 ms de manutenção. A confirmação
   agora solicita nova admissão de entrada quando a CPU está dormindo.
   No ensaio anterior, o primeiro ACK apareceu em 3.004.500 ns; após a
   correção apareceu em 2.004.750 ns, com prontidão nominal em 2.004.000 ns.
   Os instantes são relativos à época, em unidades do backend experimental.
3. No serviço de uma CPU, o avanço de idle podia deixar a fase global
   atrás da fase própria por menos de um picosegundo. O zero grant desse
   serviço não executa o sync do provedor exclusivo; CLOCK_SET era então
   recusado com EAGAIN. A publicação do tempo já concluído foi estendida
   ao serviço de uma CPU. O caminho com pares de CPUs continua limitado
   pela fronteira dos pares; clocks independentes continuam pendentes.

## Validação

Passaram em GCC e MSVC: 512 combinações de saída, 1.280 casos de IRQ,
13 registradores protegidos, acessos inválidos atômicos, gates e a
sequência nominal PMC 4 → 12 → 6 → 84 MHz. Também passaram as regressões
portáteis selecionadas de GPIO STM32/ESP32/AVR e registro de CPU.
O primeiro circuito exclusivo completo passou com cinco IRQs de PMC,
uma IRQ12 elétrica, leitura PDSR, saída PB27 carregada e retirada dos mapas.

| Campanha | Resultado |
|---|---|
| Composição nativa integral | 916 unidades recompiladas, duas tarefas; 20 clientes GCC/MSVC de serviço/ABI/idle, clocks legado e racional |
| Sessões M3 em clocks fixos | 48 processos GCC/MSVC, 96 épocas, ELF/BIN, 4/12/84 MHz, exclusivo/serviço, dono principal/worker e recusas de perfil |
| Novo circuito PMC/PIO | 48 processos MSVC, 96 épocas; fatores 1/1,5/2/2,5/3/Livre, duas origens, exclusivo/serviço e idle 0/1; traces virtuais idênticos |
| Regressões anteriores | 168 processos Xtensa e 280 do Core ARM/AVR/áudio/IPC; códigos de saída e traces selecionados preservados |
| HAL F411/F401 | 67 casos com a nova DLL e os 80 objetos atuais do Core; traces de referência preservados |

Os 448 processos de regressão conservam os provedores identificados nas
linhas de comando históricas; não são 448 ensaios da DLL ARM nova. A DLL
nova é exercitada diretamente pelos clientes nativos, pelas duas campanhas
M3 e pela campanha HAL. Os diretórios aceitos foram preservados, com build
em cópia privada. Permaneceram idênticos 79 de 80 objetos comuns do Core;
a unidade de dados gerados foi recompilada. A unidade do novo oráculo e
o modelo PMC foram recompilados explicitamente na cópia após os ajustes,
com seus hashes anteriores/atuais registrados em `warmSourceDelta`.

Os primeiros probes também expuseram falhas do próprio ensaio: parser
de saída CTest excessivamente estrito, símbolo de loop sem marcação Thumb
e oráculo que não considerava ceil do tempo nem a fase preservada entre
épocas do serviço. Esses probes são diagnósticos, não evidência de aceite
nem justificativa para arredondar o relógio do backend.

## Evidências e reprodução

[Manifesto verificado](execucao/r08-sam3x-pio-clock/manifesto.json) e
[arquivo textual com 1.357 entradas](execucao/r08-sam3x-pio-clock/evidencia-texto.zip).
O pacote contém relatórios, fontes próprias, receita da composição nativa,
comandos e logs. Probes diagnósticos estão classificados sem aceite.
Binários, ROMs, áudio e logs privados de saúde do PC ficam fora do pacote.

Reprodução: `test_service_api.py --full --time-matrix --jobs 2` recompila
o provedor a partir da composição-base identificada no manifesto;
`test_sam3x_pio_clock.py --native <build/report.json> --core <referência/report.json> --output <nova>`
executa a matriz completa e as 448 regressões. `--smoke` é diagnóstico;
`--warm-build` valida/copía um smoke aceito e força a recompilação das
unidades com alterações explicitamente permitidas/registradas. O runner
de sessões é `test_sam3x_session.py`; a comparação HAL usa
`replay_checked_hal.py`, sempre com diretórios novos e duas compilações.
O publisher verifica novamente os hashes e a matriz antes de arquivar.
Esse pacote não encerra a distribuição reconstruível em checkout limpo.

Esta etapa acrescenta funcionalidade e corrige temporização. Não foi
medido ganho novo de throughput, IRQ100k ou execução sustentada global.

O firmware de ensaio é próprio, montado para Thumb Cortex-M3, com
vetores, inicialização dos controladores e WFI. O handler PIO registra
IPSR28 e apaga PB27 após a borda real de PB26. Não é Arduino SystemInit,
sketch ou HAL de fabricante. O oráculo usa unidades de 1/21 ps, verificando
as fases sub-ps preservadas entre épocas e a admissão na grade antiga de CPU; os instantes
publicados pelo Core usam ceil da conclusão exata. Os fatores de velocidade
alteram apenas pacing de parede e foram comparados por trace virtual.

## Limites que continuam abertos

As contagens XTST e PLLACOUNT usam oito ciclos lentos por unidade.
A seleção da fonte e do MCK usa uma latência nominal explícita de um
ciclo lento; não se declara essa duração como temporização física.
O RC rápido permanece em 4 MHz; retuning, falha/perda de clock, UPLL,
PCK, calibração, PCR e modos de baixo consumo não são implementados.
Gates de dispositivos fora de PIO A–D são recusados.

Filtros/debounce, sincronizador físico de entrada e produtores A/B não
estão implementados: habilitar filtro ou entregar uma linha a A/B no
adaptador é recusado. A seleção A/B isolada do IP é estado de configuração,
não um gerador de sinais. WPVSRC usa o offset relativo em bytes, uma das
codificações admitidas na descrição, sem certificar o código de silício.
O watchdog aceita somente a desativação, com semântica de escrita única;
contagem/reset do watchdog continuam pendentes. EEFC não programa Flash,
não implementa comandos, IRQ de prontidão ou mudança do modo de acesso.

Continuam abertos boot ROM/GPNVM, espelhos SRAM, demais IPs SAM e PDC,
startup/corpus Arduino SAM reais, placa e UI, frequências independentes
em serviços de vários MCUs, lifecycle/restart/unload/rollback, distribuição
reconstruível/licenças, soak/RSS, desempenho sustentado/IRQ100k e os
outros alvos da auditoria. A meta integral permanece ativa.
