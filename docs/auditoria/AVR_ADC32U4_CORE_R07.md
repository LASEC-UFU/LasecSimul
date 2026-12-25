# ADC nominal do Leonardo no Engine e Core

Continuação da [auditoria](AUDITORIA_ARQUITETURAL_LQEMU.md), após o
[Timer4](AVR_TIMER4_CORE_R07.md). Esta entrega acrescenta o ADC nominal
do ATmega32U4; não aprova a placa inteira, USB, todos os modos do ADC ou
o framework Arduino completo. A meta integral permanece ativa.

## Contrato e referência

Referência primária: [ATmega16U4/32U4, 7766J, abril de 2016, capítulo
24](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-7766-8-bit-AVR-ATmega16U4-32U4_Datasheet.pdf).
O modelo é próprio e compartilha a agenda de conversão existente com o
328P, mantendo as diferenças explícitas por chip.

| Recurso | ATmega32U4 aceito nesta entrega |
|---|---|
| Canais externos | ADC0/1/4/5/6/7 em PF; ADC8/9/10 em PD4/6/7; ADC11/12/13 em PB4/5/6 |
| Mux | ADMUX low cinco bits e MUX5 em ADCSRB; extensões 32–37 selecionam ADC8–13 |
| Referências nominais | AVCC 5 V ou interna ideal 2,56 V |
| Entradas internas | bandgap ideal 1,1 V em mux 30; ground em 31 |
| Registradores | ADCL/H, ADCSRA/B, ADMUX, DIDR0 e DIDR2, 0x78–0x7e |
| Desabilitação digital | DIDR0 bits 0/1/4/5/6/7; DIDR2 bits 0–5; não altera a entrada analógica |
| Interrupção | vetor ADC 29, linha checked 28 sem reset; independente dos timers; ADIF W1C e ACK na entrada |
| Clock | ADPS 0/1 equivalentes a /2, depois /4 até /128 |
| Modos | single-ended por software e free-running |
| Tempo | primeira conversão 25 clocks, demais 13; sample 13,5/1,5 após o início; início na próxima subida do clock dividido |
| Dados | ADCL trava os dois bytes, ADCH destrava; conversão perdida durante lock não é publicada depois |

O perfil 32U4 usa `floor(Vin*1023/Vref)`, saturado em 1023, conforme a
equação single-ended da seção 24.8. O 328P mantém seu contrato anterior
`floor(Vin*1024/Vref)`. Não se usa a simples troca de nome do chip como
certificação de equivalência. A equação nominal e a descrição textual
de LSB do datasheet não substituem caracterização da curva de transição:
limiares físicos, erro de meia LSB, offset, ganho, ruído e settling não
foram certificados em bancada. Esse limite fica explícito no header e
nos oráculos.

Conversões com AREF externo, canais ausentes ADC2/3, diferenciais/ganho,
temperatura, high-speed/ADHSM, ACME e disparos diferentes de free-running
continuam recusadas. Combinações intermediárias de MUX podem ser escritas
enquanto o ADC está ocioso, para permitir a sequência de configuração
dos dois registradores; isso não implementa a conversão selecionada.
ADSC recusa antes de iniciar uma conversão sem suporte. Durante atividade,
uma seleção futura sem suporte recusa sem consumir tempo ou estado.

`lq_avr_adc_channels_at` recebe seis valores para 328P ou quatorze posições
na numeração física do 32U4, com ADC2/3 sem consumidor. A API antiga de
seis canais permanece exclusiva do 328P e recusa 32U4 antes de ler o
array. Amostragem aceita a atualização elétrica no mesmo timestamp antes
de capturar o valor. Entradas, prescaler, flags, epochs e recusas mantêm
as garantias atômicas anteriores; `UINT64_MAX` é reservado.

## Testes e integração

O teste próprio novo cruza 12 canais, oito códigos de divisor, duas
referências e 1024 códigos: 196.608 casos por compilador. Outros 4.092
casos conferem os dois lados dos limiares inteiros em microvolts. Inclui
MUX5 antes/depois da borda inicial, seleção retida, data lock, IRQ/máscara/
W1C, entradas internas, DIDR, combinações sem suporte e dezesseis
partições de free-running até `UINT64_MAX-1`.

Passaram 26 controles negativos 32U4 e os 20 controles anteriores do Uno,
em GCC e MSVC, compilando os defeitos com Werror/WX antes de rejeitá-los.
O primeiro ensaio encontrou um defeito real: ADSC copiava ADMUX para o
estado provisório sem copiar MUX5; canais estendidos cujo low mux era
2–5 falhavam na validação antes da borda. A correção copia os dois campos
também no pedido. Na borda de início ambos são capturados novamente.
A tentativa e os fontes anteriores integram o histórico da evidência.

O primeiro circuito nativo também detectou um erro que o teste unitário
e o contrato direto compartilhavam: o vetor ADC 29 havia sido passado
como linha checked 29. A API exclui reset; a linha correta é 28. A ISR
compilada com `ADC_vect_num` do header oficial não executou, expondo a
divergência. O modelo, adaptador e oráculos foram corrigidos para linha
28; o firmware ficou intacto. Um controle adicional reinstala o erro
29 e precisa ser rejeitado em ambos os compiladores. Fontes, build e
logs da falha são preservados e a composição corrigida é testada novamente.

O Engine passou em 84/84 testes por compilador nesta composição. Os controles
do provider checked e sua cobertura de permissões por byte continuam
incluídos. A campanha Core aprovou 1.592 cenários e 3.148 épocas declaradas,
sem reutilizar execuções da tentativa anterior. Inclui os 822 cenários
da composição Timer4 imediata, repetidos com os fontes e providers atuais.

O adaptador liga os doze canais às tensões aceitas do circuito, mantém a
conversão em ciclos locais, publica a linha 28 e reinicia o ADC em Stop/Start.
Leonardo passa a 19 regiões/18 fontes de IRQ; Uno continua em 14/14.
Os índices dos módulos anteriores não mudam. DIDR remove apenas a leitura
digital do pad correspondente, inclusive nos canais distribuídos em PB/PD.

O contrato direto repete os doze canais e duas referências em duas
origens: 48 conversões por execução. A atualização no sample 1799 é
capturada; a de 1800 não altera o resultado publicado no ciclo 3271.
Verifica deadlines, largura de byte, ACK, estado após erro e reset.

O firmware próprio usa a IRQ real do 32U4, ADCSRB, ADMUX, DIDR0/2, leituras
ADCL/H e um sinal de saída PC6 com carga de 1 kohm. PC6 evita disputar PB5
com o canal ADC12. A entrada recebe um divisor de 100 ohms/1 kohm, incluindo
a carga de entrada de 10 Mohms do Core. São verificadas tensões, códigos,
leitura digital desabilitada, cinco IRQs no free-running, single conversion,
duas épocas, liberação de leases e unload da DLL AVR.

A matriz executada acrescenta 768 processos nativos e dois contratos aos
822 cenários anteriores. Todos os canais cruzam hosts/providers GCC/MSVC,
duas origens, single e free-running, com degraus antes/depois do sample.
Canais 0 e 13 cruzam 1/1,5/2/2,5/3/Livre e troca 1→3→Livre; os demais usam
Livre. Isso não significa que cada canal foi cruzado com cada taxa.
Tempos esperados do firmware: primeiro sample 1811, IRQ 3283 e período
1664 ciclos. No divisor resistivo, os códigos nominais são 929 em 5 V e
371 em 2 V; o passo posterior ao sample só aparece na conversão seguinte.

O rótulo `firstIRQ=3283` do log nativo designa o instante esperado da
flag de conclusão. O cliente observa o contador da ISR em duas janelas:
ainda não incrementado em flag+3 ciclos e incrementado em flag+40. Não
mede um timestamp exato da primeira instrução da ISR. A prova de borda
exata da flag/amostragem vem dos contratos do periférico; a ligação
nativa verifica vetor correto, execução e efeitos observáveis dentro
dessas janelas. O teste não certifica todas as latências físicas da CPU.

## Arduino, composição e pendências

O probe com a imagem original do Leonardo, conservada por hash, passa de
ADCSRA, PC 2044/ciclo 1179, para a configuração USB em 0xd7, PC 2096/ciclo
1205. Setup ainda não recebe aceite: os resultados permanecem 165/165.
Uno mantém main/init originais no ensaio digital, duas escritas e resultado
1/0 no ciclo 510. Nenhum patch foi aplicado ao SDK. O probe identifica a
próxima fronteira; não é execução original de analogRead no circuito.

Os builds usam cópias privadas dos grafos aceitos, caches novos e identidade
de objetos registrada. O limite é de dois jobs totais, com fases de build
e testes nativos sequenciais. Não é um build independente sem scratchpad.
Na repetição após corrigir a IRQ, cada grafo executou 23 passos de build.
Foram preservados 139 de 142 objetos no GCC e 138 de 145 no MSVC, em
relação à primeira integração. As diferenças próprias incluem o modelo
ADC, adaptador e contrato que usavam a linha errada; no MSVC há também
objetos de identificação/configuração gerados. O manifesto registra os
caminhos e hashes, sem apresentar esse build incremental como limpo.
Não foi medido ganho de throughput. O caminho analógico acrescenta trabalho
ao Leonardo; custo, RSS e soak ainda precisam de medição na composição final.

[Manifesto e evidência textual](execucao/r07-avr-adc32u4-core/manifesto.json)
preservam fontes próprios, logs, comandos, deltas e tentativas, sem
binários, corpo do SDK, PDFs/imagens do datasheet ou logs privados do PC.

Entry points: `test_avr_adc32u4_controls.py`, `test_avr_adc_controls.py`,
`test_avr_loader.py --avr-checked --jobs 2`, `test_avr_adc32u4_core.py`
e `collect_avr_adc32u4.py`, em `engine/integration/qemu-static`.
Cada output precisa ser novo; reports pinados, hashes e `commands.json`
identificam os inputs efetivos e flags. Dependências externas desses
runners permanecem parte do gate R02 aberto.

USART1/USB do Leonardo, modos avançados do ADC/timers, ISA/corpus completo,
fidelidade física, as demais plataformas, lifecycle global, fonte/build/
CI/notices/licenças independentes, IRQ100k/causalidade de 1,71x, soak/RSS e
fatores globais FPGA/CLP/gráficos/áudio continuam abertos.
