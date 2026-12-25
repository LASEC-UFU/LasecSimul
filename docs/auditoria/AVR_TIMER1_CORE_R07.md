# Timer1 de 16 bits no Core — R07 parcial

O modelo próprio do Timer1 acrescenta contagem, comparadores, flags e IRQs
aos dois perfis AVR. A inicialização original do Arduino já passa por TCCR1B,
antes ausente; a imagem conservada avança até Timer2 no Uno e Timer3 no
Leonardo. Nenhum desses próximos periféricos é substituído por armazenamento
sem comportamento para aparentar suporte.

## Capacidade finita

| Modo WGM | Contagem implementada | TOP |
|---|---|---|
| 0 | normal de 16 bits | 65535 |
| 1/2/3 | phase-correct interno | 255/511/1023 |
| 4 | CTC por OCR1A | OCR1A de 16 bits |
| 5/6/7 | fast PWM interno | 255/511/1023 |

O modelo cobre clock interno /1,/8,/64,/256,/1024, prescaler livre enquanto
CS=0, GTCCR PSRSYNC/TSM, supressão de compare após TCNT, buffer de OCR,
W1C e máscaras independentes. Há dois comparadores no 328P e três no 32U4,
com vetores próprios; a entrada efetivamente aceita pela CPU limpa somente
a flag correspondente. A captura possui API explícita com seleção de borda,
ICR e IRQ; **não está ligada a um pad físico no Core**.

Os acessos de escrita de 16 bits usam TEMP compartilhado: high prepara TEMP,
low efetiva a palavra. Ler TCNT/ICR low captura high em TEMP; a leitura high
retorna TEMP, inclusive após interferência de outro acesso. Ler OCR não
usa TEMP. O avanço trabalha com órbitas e distâncias a eventos, sem percorrer
cada ciclo de uma longa janela. O deadline é puro e aponta a primeira flag
nova possível, incluindo transferências de buffer e compare suprimido.

Os comparadores observam o contador anterior à borda; a transferência de
OCR em phase-correct ocorre ao atingir TOP, preservando o comparador anterior
por uma borda. TOV é publicado ao atingir BOTTOM. Em fast PWM, buffer/TOV
ocorrem em TOP→BOTTOM. São convenções do modelo digital ensaiado, **sem
certificação de fase física do barramento ou bancada**.

COM/saídas OC, clock externo T1, filtro ICNC, modos 8–15, power reduction e
mux/captura de pad continuam ausentes. Escritas de contador acima do TOP
nos modos PWM fixos são recusadas pela política finita, não apresentadas como
exceção do silício. Falhas preservam modelo e saída, inclusive no futuro.

Referências: [datasheet ATmega328P](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7810-Automotive-Microcontrollers-ATmega328P_Datasheet.pdf),
[acessos de 16 bits](https://onlinedocs.microchip.com/oxy/GUID-EC8D3BAB-0B5E-454F-AB6E-6A7C91C6F103-en-US-3/GUID-A7CE312E-676A-4DC2-B0C1-0A78575A1F85.html)
e headers originais de cada part number da toolchain, identificados na
construção dos firmwares. Nenhum corpo de SDK entra na evidência publicada.

## Integração

O adaptador existente passa a expor Timer1 em três blocos lógicos: controle/
palavras em 0x80–0x8b ou 0x8d, flags em 0x36 e máscara em 0x6f. O byte
reservado 0x83 continua recusado. Os blocos anteriores do Timer0 permanecem.
Os números de regiões passam de 6/8 para 9/11, sem alterar o mapa de pads.
O descritor ainda é de CPU/laboratório, sem alegação de placa completa.

GTCCR pertence ao bloco anterior do Timer0, mas sua escrita agora prepara
cópias dos dois modelos e só efetiva ambas se os dois pedidos forem válidos.
Clocks locais têm a mesma origem de época e fase do prescaler. O Scheduler
recebe deadlines/IRQs dos dois timers; o aceite de uma fonte não limpa flags
da outra. Reset/Stop/Start reinicializam os dois modelos no novo instante
local, conservando a origem global do circuito.

O grafo comum aceito é preservado. O runner recompila o adaptador, o modelo
Timer1 e os clientes, ligando os objetos novos antes do arquivo host antigo.
Os mapas positivos precisam excluir o membro antigo do adaptador; um
executável negativo, ligado sem os objetos novos, precisa incluir esse
membro e falhar ao acessar Timer1. Os 80 objetos comuns por compilador são
conferidos pelos hashes publicados. Não há rebuild independente do Core
inteiro, nem alteração dos artefatos de referência.

## Oráculos

`avr_timer1_test.c` usa formas fechadas de contador e uma linha de tempo de
flags separadas do avanço por órbitas da implementação. Por compilador:

- 3.840 combinações de modo, divisor, início e duração, incluindo limites
  de 16 bits e a volta perdida de TOP em CTC.
- 131.072 valores de palavra nos dois modelos, TEMP interferente, high sem
  commit imediato, OCR independente de TEMP e leitura atravessando rollover.
- 140 deadlines puros, incluindo buffers pendentes, mais 80 comparações de
  partição até UINT64_MAX com o estado inteiro preservado.
- 32.768 combinações W1C/máscara, captura, reconhecimento de IRQ, sincronismo
  dos dois prescalers e recusas atômicas de recurso e tempo do perfil.

Oito defeitos privados por compilador precisam compilar com `-Werror`/`/WX`
e ser rejeitados: high imediato, OCR usando TEMP, TOV atrasado, buffer
imediato, máscara de captura errada, PSRSYNC ausente, deadline sem fase e
compare não suprimido. São 16 controles semânticos além dos positivos.

O contrato do adaptador verifica largura de byte, GTCCR transacional,
deadline, IRQs simultâneas de Timer0/1 com aceites independentes e épocas.
A primeira compilação desse teste tentou obter wakeups pela interface
marcadora CheckedTimedModule; os métodos pertencem a QemuModule. O teste
foi corrigido e a tentativa anterior foi preservada. Não houve alteração
do modelo para contornar o teste.

A regressão adicional de Timer0 detectou expectativas antigas de topologia:
três blocos de timer e três linhas de IRQ. Elas foram atualizadas para os
seis blocos lógicos e sete/oito fontes da composição, conservando os índices
e todas as verificações temporais do Timer0. As fontes novas precisam estar
inativas enquanto Timer1 estiver desabilitado. A passagem anterior e a
falha ficam preservadas. A campanha completa repetida com o teste novo passou.

A análise final também preserva uma falha de consulta do hash de `avr-gcc.EXE`:
o caminho Windows havia sido normalizado antes da consulta à chave original.
A correção conserva a chave publicada e a análise completa foi repetida com
sucesso, sem alterar modelo, firmware ou resultados temporais.

## Firmware e circuito

O assembly próprio configura OCR1A=0x0123 e usa ISR real, leituras low/high
de TCNT1, RAM e PB5 com resistor de 1 kohm. O prescaler /8 começa após a
escrita de controle; as primeiras bordas previstas, em ciclos locais, são:

| Cenário | Primeira flag | Período | IRQs por época |
|---|---:|---:|---:|
| CTC (modo 4) | 2360 | 2336 | 5 |
| Phase-correct (modo 1) | 4104 | 4080 | 5 |
| Normal, início 0xfff0 | 152 | 524288 | 1 |

As observações anteriores à escrita da ISR exigem o contador de eventos
ainda inalterado; as posteriores exigem o incremento, leitura de TCNT no
CTC, firmware saudável e GPIO alternando 4,807692 V/0 V. Stop exige leases
retirados e DLL ausente. Esses ensaios não substituem comparação física.

A matriz CTC cobre GCC/MSVC, os dois providers, sete configurações de taxa
(incluindo Livre e troca 1→3→Livre) e duas origens. Phase-correct e normal
têm subconjuntos declarados; não são apresentados como a matriz completa
de todos os modos/recursos. Os clientes de relógio, construtores, GPIO e
Timer0 são recompilados com o adaptador novo para as regressões pertinentes.

Passaram 78/78 testes Engine por compilador, 16 controles semânticos,
136 processos Timer1/272 épocas, quatro contratos e quatro controles com
adaptador anterior recusado. As regressões passaram em 88 processos/176
épocas: 60 de relógio, oito de construtores, quatro de GPIO e 16 de Timer0.
Os quatro probes diagnósticos do framework preservado concordam nos dois
compiladores: Uno chegou a PC 554, ciclo 110, Timer2B (0xb1); Leonardo a
PC 1954, ciclo 1134, Timer3B (0x91). Antes ambos paravam em TCCR1B (0x81),
nos ciclos 93/1117. Isso identifica os próximos gates; não aprova o startup.

[Manifesto e evidência textual](execucao/r07-avr-timer1-core/manifesto.json)
registram fontes próprios, comandos, mapas, logs e identidades dos artefatos,
sem DLL/ELF/objetos, corpos do SDK ou logs privados do PC. Os builds usam
até dois jobs e os testes são sequenciais.

Timer2/Timer3 e os próximos acessos do startup original, PWM nos pads,
demais periféricos/ISA, USB, placas/fidelidade, distribuição/CI/licenças,
lifecycle global, soak/RSS, IRQ100k, sete plataformas completas e velocidades
globais FPGA/CLP/gráficos/áudio permanecem abertos. Não foi medido ganho de
throughput. A meta integral da auditoria continua ativa.
