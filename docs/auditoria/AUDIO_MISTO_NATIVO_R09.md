# Áudio e instrumentos no circuito misto — R09 parcial

Continuação: as [notificações Core/GHDL](NOTIFICACOES_FPGA_R09.md) reduziram
o tempo observado e completaram depois a matriz funcional de 14 cenários,
com os mesmos hashes. Os dados abaixo conservam a rodada inicial de um
cenário; interface/monitor e throughput sustentado continuam pendentes.

Em 25/12/2026, passou o primeiro cenário com **F411 checked, CLP e GHDL
reais, AudioOut, osciloscópio e analisador lógico**. O caminho é serviço de
um core em Livre. É um ensaio inicial finito; não aprova os outros fatores,
reprodução de áudio, consumidor Webview ou velocidade sustentada.

## Circuito e consumidores

O fixture existente conserva a cadeia FPGA → CLP/TON → PA0/EXTI0 do F411 →
PC13 → reconhecimento FPGA. `MixedAudioCapture.hpp` liga PC13 à entrada
diferencial de áudio a 48 kHz, com retorno explícito e impedância de 1 MΩ
para medição. Isso não é teste da carga padrão de alto-falante de 8 Ω.
O osciloscópio captura MCU, CLP, reconhecimento FPGA e contador; o analisador
lógico captura os quatro bits do contador, MCU, CLP e reconhecimento.
Os dois instrumentos gráficos amostram a cada 100 µs virtuais.

As assinaturas usam as APIs reais de histórico/entrega/ACK do Core. Os
consumidores gráficos e o leitor rápido de áudio confirmam seus dados;
o leitor lento de áudio conserva o crédito até provocar retenção.
Passaram **quatro retenções**, com posição do checked dentro do limite,
estabilidade enquanto o ACK lento não chega e pausa preservada após o ACK.
Os dois leitores de áudio produziram bytes idênticos.

O término em 805.000.001 ns produziu:

| Histórico | Linhas | Primeiro / último timestamp |
|---|---:|---|
| Áudio, cada leitor | 38.641 | 0 / 805.000.000 ns |
| Osciloscópio, quatro canais | 8.051 | 0 / 805.000.000 ns |
| Analisador lógico, oito canais | 8.051 | 0 / 805.000.000 ns |

Cada timestamp de áudio foi conferido contra a grade racional de 48 kHz.
As tensões são finitas, ficam baixas antes do TON e altas após a margem
de atendimento do MCU. Continuam passando os oito pontos do circuito:
contador FPGA, scan CLP, TON, saída do MCU e reconhecimento.

Stop fecha as capturas, preserva os bytes dos três instrumentos e libera
as assinaturas após consumir a cauda final. A execução intermediária sem
esse fechamento consumia apenas 8.050 linhas do analisador: a última ainda
estava aberta. Esse resultado foi preservado e não foi usado como aceite
da cauda completa. Também foram preservadas a falha de compilação por tipo
do limite e a expectativa inicial incorreta de assinatura já admitida.

## Construção, limites e próximo gate

O teste recompila somente o cliente MSVC, gera os firmwares próprios e
reutiliza os 80 objetos comuns e a biblioteca host da campanha de pump de
serviço. Usa a DLL ARM de produto
`6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`.
Os hashes das entradas/artefatos são conferidos antes/depois. Nenhum fonte
de produção, provider ou artefato aceito foi alterado. No máximo dois jobs;
campanhas sequenciais. O controle de firmware sem eco foi recusado pela
checagem do circuito, e a regressão FPGA/CLP sem MCU passou no cliente novo.

O processo final levou **156,95 s reais para o cenário de 805 ms virtuais**.
Esse tempo inclui partida, pausas, aquisição, ACKs e encerramento; não é
uma janela isolada de throughput. A carga conjunta expõe um custo elevado.
O Core em `FpgaComponent::advanceLockstep()` e o VPI no GHDL têm esperas
de 1 ms em seus laços de polling no Windows. Essa constatação de código
orienta um comparador de espera; ainda não isola a causa de todo o tempo.
Qualquer alteração deve preservar TIME_REACHED, ordem, limites e timeout.

O runner ganhou `--audio` e `--smoke`. O aceite publicado é explicitamente
`--audio --smoke`: **um cenário serviço/Livre**. Ainda faltam a matriz de
1,00x a 3,00x/Livre e trocas com esses consumidores juntos, exclusivo,
coortes/reinícios, consumidor gráfico da interface, monitor sonoro, execução
longa/RSS e capacidade sustentada. IRQ100k e os demais gates integrais da
auditoria permanecem abertos; a meta continua ativa.

[Manifesto](execucao/r09-mixed-audio-native/manifesto.json) e
[pacote textual](execucao/r09-mixed-audio-native/evidencia-texto.zip): 63
entradas com comandos, logs, hashes e fontes próprios das quatro épocas.
Não incluem binários, corpos de terceiros ou logs privados do computador.

```text
python engine/integration/qemu-static/test_checked_three_engine_speed.py --core-manifest <report-pump-servico> --native-manifest <report-nativo> --worker <worker-hello> --output <pasta-nova> --audio --smoke
```
