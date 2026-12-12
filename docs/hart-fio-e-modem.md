# HART no fio do 4–20 mA e o Modem HART

No LasecSimul, o HART passa a ser **um sinal elétrico no laço 4–20 mA**, como
no hardware real. Um transmissor (dispositivo HART padrão, LD301, …) não tem
mais porta serial: um PC só fala com ele por um **Modem HART ligado em série no
laço**.

## Montagem

```
 +24 V ──[ R 250 Ω ]──(L+) MODEM HART (L-)──(LOOP+) TRANSMISSOR (LOOP-)── 0 V
                         │                      │
                     COM do PC              HIGH/LOW : pressão do processo (LD301)
                  (PACTware, DTM)
```

- **Fonte**: 24 V (qualquer fonte de tensão).
- **Modem HART** (paleta *Protocolos Industriais › HART*): mesmo aspecto do
  LasecPlot, com LEDs Tx/Rx e botão **Abrir/Fechar** da porta COM. Ele é ligado
  **em série** pelos terminais **L+ / L-** e tem um **resistor interno de 250 Ω**,
  a carga HART. Com ele, o resistor externo é opcional.
- **Transmissor**: terminais **LOOP+ / LOOP-** no laço. No LD301, conecte
  dois sliders ou saídas da planta às entradas de sinal **HIGH** e **LOW**.
  A pressão medida é HIGH menos LOW, em mmH2O@20C. Para simular pressão
  manométrica, mantenha LOW em zero. No TT301 (HART 7), conecte um slider ou a
  saída da planta à entrada de sinal **TEMP**, em °C (`docs/tt301-audit.md`). O
  dispositivo HART padrão mantém as entradas elétricas **S+ / S-**.
- **PC**: em *Ligação com o PC*, escolha **Serial (COM / CNC)** ou **UDP**.
  - **Serial**: *Porta serial* é uma lista com as portas que existem no PC.
    Para ligar o PACTware/DTM sem cabo nem modem físico, escolha **Criar porta
    virtual…** no fim da lista e digite o nome da porta que o PACTware vai usar
    (ex.: COM3). Veja [Porta serial virtual](#porta-serial-virtual-windows).
    O PACTware conecta nessa COM3, a 1200 bit/s 8O1. Uma porta virtual aparece
    na lista como `COM3 (virtual LasecSimul)`. Um par com0com que você mesmo
    tenha criado (COMx ↔ CNCBx) continua funcionando como antes: o modem abre
    uma ponta e o PACTware usa a outra.
  - **UDP**: o modem escuta em *Endereço UDP local*:*Porta UDP* (padrão
    127.0.0.1:5094). Cada datagrama recebido é um quadro HART que vai para o
    fio; a resposta volta inteira, num datagrama, para quem enviou.

  Com a simulação rodando, clique em **Abrir** no modem. Se a porta digitada
  não existir no PC, o LasecSimul oferece criá-la como porta virtual e abre em
  seguida.

## Porta serial virtual (Windows e Linux)

O LasecSimul cria a porta serial em que outro programa (PACTware, terminal
serial, supervisório) se conecta. Não é preciso instalar o com0com à parte nem
buscar o driver no Windows Update. Serve ao Modem HART e à Serial Port.

### No Windows

- **Criar**: na lista *Porta serial* do Modem HART ou da Serial Port, escolha
  **Criar porta virtual…**, ou use o comando *LasecSimul: Create Virtual Serial
  Port*. Digite o nome (COM1–COM255, ou um nome simples como `PACTWARE1`). O
  Windows pede permissão de administrador uma vez. Na primeira porta, o
  LasecSimul também instala o driver, o que leva uns 20 s.
- **Usar**: o componente guarda só o nome (`COM3`). O outro programa abre a
  COM3, que aparece no Gerenciador de Dispositivos em *Portas (COM e LPT)*. A
  simulação abre a outra ponta, oculta, chamada `LSIM_COM3`. O Core e o plugin
  da Serial Port fazem essa troca sozinhos. Sem a ponta oculta, o nome é aberto
  como antes (porta real ou par com0com seu).
- **Remover**: comando *LasecSimul: Remove Virtual Serial Port*. A porta
  continua existindo depois de fechar o VS Code e de reiniciar o PC até ser
  removida. Desinstalar a extensão não remove as portas.
- **Driver**: com0com 3.0.0.0, o mesmo pacote que o Windows Update instala
  ("Vyacheslav Frolov - CNCPorts", com assinatura WHQL da Microsoft). Por isso
  ele carrega com Secure Boot ligado. Vão no VSIX só o driver, os `.inf`/`.cat`
  e o `setupc.exe`/`setup.dll` (`bundled/com0com`, montado por
  `scripts/com0com-payload.js`), com a licença GPL e o fonte. Se o PC já tiver
  um com0com instalado, os pares existentes passam a usar esse mesmo driver. O
  driver é x64: não funciona em Windows ARM.
- **Sem administrador** (laboratório com conta restrita): quem tem a senha de
  administrador cria as portas uma vez. Depois, qualquer usuário usa as portas
  sem permissão especial.

### No Linux

Mesmos comandos e mesma lista, sem driver, sem `sudo` e sem espera: a porta é um
par de pseudoterminais mantido por um processo do próprio LasecSimul
(`lasecsimul-core --virtual-serial-port COM3`).

- **Criar**: **Criar porta virtual…** na lista *Porta serial*, ou *LasecSimul:
  Create Virtual Serial Port*. Digite um nome, por exemplo `COM3`.
- **Usar**: no componente, o nome é `COM3`. No outro programa, use o caminho que
  o LasecSimul mostra ao criar a porta, `/run/user/<seu número>/lasecsimul/COM3`.
  Exemplo: `minicom -D /run/user/1000/lasecsimul/COM3`. Programas que só oferecem
  uma lista não mostram essa porta; é preciso digitar o caminho.
- **Duração**: a porta continua aberta com a simulação parada e com o VS Code
  fechado. Ela acaba quando você sai da sessão ou desliga o computador, e o
  LasecSimul a recria ao abrir o VS Code.
- **Remover**: *LasecSimul: Remove Virtual Serial Port*.
- Cada usuário do computador tem as suas portas; os nomes não se misturam.
- Portas físicas aparecem na mesma lista (`/dev/ttyUSB0`, `/dev/ttyACM0`). Para
  abri-las, o usuário precisa estar no grupo `dialout`.

## Vários transmissores no mesmo laço (multiponto / polling)

```
 +24 V ──[R 250 Ω]──(L+) MODEM HART (L-)──┬──(LOOP+) LD301 #1 (LOOP-)──┐
                                          ├──(LOOP+) LD301 #2 (LOOP-)──┤
                                          └──(LOOP+) LD301 #3 (LOOP-)──┴── 0 V
```

- **Ligação**: todos os transmissores ficam no **mesmo par de fios**, ou seja,
  em paralelo entre si. Uma fonte, um modem e uma porta serial (ou UDP) atendem
  todos.
- **Endereço de polling**: dê a cada transmissor um *Polling address* diferente
  (1–15).
  - Num transmissor HART 5, como o LD301, endereço ≠ 0 coloca o aparelho em
    multiponto: a corrente fica fixa em 4 mA e o laço passa a medir N × 4 mA
    (3 aparelhos = 12 mA = 3,0 V sobre 250 Ω).
  - Num dispositivo HART 7, como o TT301, desmarque também *Corrente de loop
    habilitada*.
- **Device ID**: dê a cada um um *Unique ID* diferente (ex.: 000101, 000202…).
  É o endereço longo que o PACTware usa depois da varredura. Duas instâncias
  com o mesmo ID responderiam juntas, gerando colisão, como no campo.
- **Como o mestre encontra os aparelhos**: varre o Comando 0 em quadro curto,
  endereço 0, 1, 2…; só o aparelho daquele endereço responde. Depois usa o
  endereço longo de cada um.
- **Por que não em série**: com os transmissores em série, a corrente do laço
  seria uma só, e cada transmissor é uma fonte de corrente que regula essa
  corrente. Dois em série brigam pelo mesmo valor. Por isso essa montagem não é
  suportada (nem testada); o multiponto HART é sempre no mesmo par de fios.

## O que acontece no fio (Bell 202)

| Sentido | Como é transmitido | Amplitude |
|---|---|---|
| PC → transmissor (pedido) | O modem soma uma **tensão** FSK em série no laço | ≈ 500 mV p-p (propriedade *Amplitude de transmissão*) |
| Transmissor → PC (resposta) | O transmissor soma **±0,5 mA** FSK à sua corrente de 4–20 mA | 1 mA p-p |

- **Codificação**: "1" = 1200 Hz e "0" = 2200 Hz, com fase contínua, a
  1200 bit/s. Cada caractere tem 11 bits (início, 8 dados, paridade ímpar,
  parada), como no HART real.
- **Valor médio**: a portadora tem média zero, então a corrente média continua
  sendo o valor 4–20 mA da variável.
- **Demodulação**: os receptores (modem e transmissor) demodulam **só pela
  forma de onda**. Há detecção de portadora (recebem ≥ 120 mV p-p e ignoram
  ≤ 80 mV p-p), cruzamentos por zero e amostragem no centro de cada bit.
- **Falhas como no hardware**: resistência de carga baixa demais, fio aberto ou
  amplitude insuficiente derrubam a comunicação, como no hardware real.
- **Turnaround**: o transmissor só responde depois que a portadora do mestre
  some, e pelo menos 1 caractere após o fim do pedido. A comunicação é half
  duplex.

## Osciloscópio (ensino)

- **Sobre um resistor de 250 Ω do laço**: aparece a **resposta do
  transmissor**, 1 mA p-p × 250 Ω = **250 mV p-p** de senoide de 1200/2200 Hz
  sobre o nível DC. Com 12 mA, o DC é 3,0 V.
- **Sobre os terminais do transmissor (LOOP+/LOOP-)**: aparece também o
  **pedido do modem**, ≈ 500 mV p-p.

  O pedido não aparece sobre o resistor externo: o transmissor é uma fonte de
  corrente, então a tensão em série do modem não muda a corrente do laço. Esse
  é o comportamento físico de um modem em série.
- **Como ligar** (propriedade **Entrada** do osciloscópio):
  - **Convencional**: CH1 num lado do resistor e **G** no outro. G é a referência
    comum dos 4 canais, como a garra de terra de um osciloscópio de bancada.
    Todos os canais passam a medir contra esse ponto.
  - **Diferencial** (2 canais isolados): CH1+ (borne 1) e CH1− (borne 2) nos dois
    lados do resistor; CH2+/CH2− (bornes 3 e 4) podem medir ao mesmo tempo os
    terminais do transmissor. Nada é ligado ao terra e G fica sem uso, como
    uma ponta diferencial.
- O transmissor só modula quando **responde** a um pedido do mestre (PC pelo
  modem). Sem tráfego HART, o traço é só o nível DC.
- **Intervalo de amostra do osciloscópio**: para ver bem a senoide, use 10–20 µs.
  O transmissor e o modem calculam a portadora a cada 20 µs, e o padrão de
  50 µs fica serrilhado.

## Propriedades do Modem HART

| Propriedade | Padrão | Efeito |
|---|---|---|
| Ligação com o PC | Serial | Serial (COM / CNC) ou UDP |
| Porta serial (COM / CNC) | COM1 | escolhida entre as portas do PC (1200 bit/s, 8 bits, paridade ímpar, 1 stop) |
| Endereço UDP local / Porta UDP | 127.0.0.1 / 5094 | onde o modem escuta no modo UDP |
| Abrir automaticamente | não | abre a COM ao iniciar a simulação |
| Resistor interno (carga HART) | 250 Ω | onde a corrente do transmissor vira tensão para o receptor do modem; com valor baixo demais (ex.: 30 Ω) a resposta fica abaixo do limiar e o PC não ouve nada |
| Amplitude de transmissão | 500 mV p-p | amplitude do pedido no fio |

## O que mudou em relação à versão anterior

- **Dispositivo HART padrão e LD301**: não têm mais *Porta serial*, *Baud rate*
  nem *Canal HART*.
- **Porta Serial (COM) e Terminal Serial**: não têm mais o protocolo "HART",
  que entregava quadros direto ao dispositivo.
- **Porta UDP direta** (que entregava quadros ao dispositivo sem passar pelo fio):
  removida da paleta. Projetos antigos ainda abrem, mas o UDP agora é uma opção
  de *Ligação com o PC* do Modem HART, passando pelo fio como a serial.
- **Ferramenta `core/tools/hart_ld301_serial_bridge`**: agora monta o laço
  físico (24 V, 250 Ω, Modem HART na COM e LD301) e roda em tempo real. Uso:
  `hart_ld301_serial_bridge CNCB2` com `python scripts/ld301_serial_check.py COM22`
  do outro lado do com0com.

## Verificação

| Teste | O que prova |
|---|---|
| `hart_physical_layer` | **17 verificações.** Modulação/demodulação de 512 caracteres sem erro com amostragem de 10–50 µs (com jitter), limiar de portadora (130 mV aceito, 60 mV ignorado), 250 mV recebidos sobre 250 Ω e 50 mV perdidos sobre 50 Ω, fim da portadora sem degrau e recorte de quadros |
| `hart_wire_loop` | **25 verificações**. Multiponto: 3 LD301 (endereços 1, 2, 3) num par, 12 mA no laço, cada endereço respondido só pelo seu aparelho, quadro longo só pelo ID certo, endereço vazio sem resposta; modem em UDP com datagramas reais. Além disso, as **16 verificações** do laço simples: numa sessão real com fonte, resistor, modem e LD301. Comandos 0, 1, 3, 13 e 15 respondidos pelo fio, byte a byte iguais ao do transmissor. Osciloscópio: 250 mV p-p no resistor, média DC inalterada, 500 mV p-p nos terminais do transmissor e pedido sem efeito na corrente. Também: endereço errado sem resposta, resistor do modem de 30 Ω sem recepção e transmissor fora do laço sem comunicação |
| `ld301_serial_check.py` pela COM real (com0com) através do modem e do fio | **131 de 135** respostas idênticas à captura do LD301 real; as 4 diferenças são defeitos conhecidos da própria captura |
| Porta virtual criada pelo LasecSimul (2026-12-10): `hart_ld301_serial_bridge COM41` e `ld301_serial_check.py COM41` | O Core recebeu "COM41" e abriu sozinho a ponta oculta `LSIM_COM41`. **131 de 135** respostas idênticas, o mesmo resultado do par com0com manual. Criar a COM41 (classe Ports) levou 17,5 s, porque o `install` do com0com reaplica o driver em todos os pares; pedir de novo uma porta existente leva 34 ms; remover, 1,7 s. Os pares COM20–COM27 que já existiam continuaram funcionando |
| Desempenho (Core em Release) | uma transação de 0,4 s simulados leva ≈ 0,2 s de CPU, mais rápido que o tempo real |
