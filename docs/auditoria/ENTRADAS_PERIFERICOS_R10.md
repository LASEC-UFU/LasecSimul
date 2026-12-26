# Entradas e mutações dos periféricos STM32

Esta continuação de R01/R10 liga os periféricos checked STM32 ao domínio
de entradas da Session real. O Scheduler prepara a declaração antes de
abrir uma sondagem privada e capturar sua revisão. A preparação consulta
metadados sob os locks já existentes; não executa a CPU nem avança modelos.

## Declaração limitada e revogável

`CheckedPeripheralAccess` permite instalar uma guarda e consultar a próxima
fronteira dos modelos. O adaptador combina RCC, timers individuais ou ligados,
USART e DMA. Estado sujo, transação de relógio pendente, relógio adiantado,
erro de consulta, encerramento ou capacidade incompleta deixam a entrada
desconhecida. Mesmo sem eventos, o horizonte fica limitado a 1 ms. Um prazo
menor do modelo prevalece: no ensaio TIM2, 10 µs prevalecem sobre esse limite.

O runtime publica com origem exata no instante aceito. A promessa não cobre
estabilidade elétrica ou do solver, tráfego externo futuro, outros MCUs ou
escritores que violem o contrato de propriedade. AVR, Xtensa e SAM sem essa
capacidade permanecem desconhecidos; uma declaração STM32 não os cobre.

As mutações invalidam a declaração antes de tocar o modelo. Durante uma
reserva privada, a guarda recusa reset, escrita, leitura com efeitos,
wakeup, alteração de entrada GPIO, atualização IRQ/captura, transação de
relógio, vinculação de memória e recriação dos módulos. Leituras puras dos
modelos aceitos e a reaplicação do mesmo nível GPIO continuam permitidas.
A preparação sem trabalho de relógio/DMA conserva a saída antecipada.

Uma tentativa de aceitar entradas durante a reserva é recusada antes do
bloco que registra falhas de periféricos. Assim, a recusa cancela a sondagem
sem converter o dispositivo em falho. A liberação da guarda ocorre após
encerramento nativo bem-sucedido; reserva viva ou restauração falha não
reabrem o acesso. Metadados retirados permitem a limpeza final.

## Evidência desta composição

- 188 processos funcionais GCC/MSVC e 18 controles negativos. Os sete
  cenários novos por compilador verificam preparação anterior à cerca,
  exceção/repetição, declaração desconhecida, restauração falha, recusa de
  mutação/liberação e limpeza após retirada.
- Cliente ligado aos objetos do Main: três processos positivos e três
  negativos. Trinta tentativas de mutação foram recusadas com estado dos
  modelos igual; a consulta pura não revogou a declaração.
- CPU ARM real: 128 KiB de RAM, 17 registradores e os cinco campos do relógio
  próprios restaurados; modelos periféricos permaneceram iguais.
- Session/Runtime reais: uma época nativa e duas sondagens, com entrada limpa
  e suja. A publicação automática só cobre a limpa, ambas recusam aceitação
  privada e nenhuma registra falha do dispositivo.
- Controles reais retiram a guarda de leitura do timer, ampliam o prazo para
  1 ms ou removem a recusa anterior ao registro de falha. Os três são detectados.
- Main oficial, seis CTests, Session/comando direto com um controle negativo,
  182 replays DMA com um controle negativo e 28 replays HAL/DMA F411 aprovados.
  O tracer HAL encaminha explicitamente a nova capacidade; os registros são
  comparados aos históricos de referência, incluindo RAM, MMIO, IRQ e relógio.
- Editor em dois locais: 56 épocas conservam históricos de referência nas
  solicitações Livre, 1,00x, 1,50x, 2,00x, 2,50x, 3,00x e troca em execução.
  A superfície VS Code é simulada pelo teste; isto não aprova a UI real.

O ensaio inicialmente tentou abrir outro backend exclusivo no mesmo
processo após seu encerramento terminal e recebeu `EBUSY`, conforme o
contrato existente. A versão aceita observa as duas condições no mesmo
runtime vivo. Não é prova de duas épocas nativas, recarga da DLL ou mudança
do contrato do serviço persistente. As tentativas anteriores foram preservadas.

O Main usa cache de desenvolvimento verificado, com um compilador por build.
A DLL ARM v9 permaneceu a mesma. Não houve reconstrução nativa nem alteração
dos grants para produzir estes resultados.

## Desempenho e evidência preservada

Foram comparadas 56 janelas IRQ100k, sem compilação, profiling ou outras
campanhas concorrentes. A DLL v9 é idêntica dos dois lados; a referência do
Core é a etapa de comandos `3615fce86`. RAM completa e 20.006 operações MMIO
permaneceram iguais. Admissão continua desligada e os grants não mudam.

| Backend | Razão mediana dos 14 pares | Pares mais rápidos | Mediana referência | Mediana candidata |
|---|---:|---:|---:|---:|
| Exclusivo | 0,996994 | 6/14 | 0,301166x | 0,296680x |
| Serviço | 0,987465 | 5/14 | 0,311366x | 0,305591x |

Há pequena piora observada, aproximadamente 0,30%/1,25% nas razões medianas
pareadas. Nos dois blocos de sete pares, as medianas candidatas também
ficaram abaixo das respectivas referências: exclusivo 0,296939/0,296421x
contra 0,302737/0,301096x; serviço 0,303617/0,308150x contra
0,311027/0,312098x. A dispersão entre pares impede atribuir com precisão todo
esse custo às novas guardas. Não há ganho demonstrado nem alegação de custo
zero. O resultado continua abaixo de tempo real e não é diretamente
comparável aos fatores históricos 1,11x/1,71x de outras composições.

O [manifesto e pacote textual](execucao/r10-peripheral-input/manifesto.json)
preservam recibos, logs, fontes próprios e referências HAL. O leitor confere
as recusas, a restauração nativa, os registros HAL completos e as estatísticas
sem carregar DLL. Dez controles renovam hashes após alterar alegações e
precisam ser recusados; os quatro pacotes anteriores continuam legíveis.
Binários, corpos de SDK, configurações e telemetria do PC não são publicados.

O pacote local de desenvolvimento está em
`build/lqemu-dev/f411-main-v9-peripheral-input-57aa43e5`. O coletor de diagnóstico
do PC foi mantido ativo.

```powershell
python engine/integration/qemu-static/verify_input_domain_evidence.py docs/auditoria/execucao/r10-peripheral-input
```

## Gates restantes

Não há aceitação de tempo futuro, reserva contínua de lotes ou aumento de
passos nativos nesta etapa. NativeCpu, memória, solver/settle, entrada externa,
artefatos, FPGA, CLP, Python, áudio e consumidores de gráficos ainda precisam
de cobertura e contratos próprios para uma janela global fechada.

Continuam abertos IRQ100k em tempo real, fatores sustentados 1,00x–3,00x/Livre,
fidelidade e hardware das sete plataformas, soak/RSS, UI real e entrega de
fontes/SDK/notices/CI/distribuição. A meta integral da auditoria permanece ativa.
