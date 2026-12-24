# AVR GPIO no McuComponent e circuito — R07 parcial

Atualização R02: uma [campanha posterior de portabilidade Windows](CORE_WINDOWS_PORTABILIDADE_R02.md) corrige os bloqueios GCC de CrashGuard e handles de threads e valida o executável completo. A falha GCC descrita abaixo permanece como resultado histórico desta campanha AVR; os novos ensaios de portabilidade não repetem nem certificam todo o corpus AVR em Core GCC.

`makeCheckedAvrGpioAdapter` liga o provider AVR ao caminho real SimulationSession/McuComponent/módulos/solver. As entregas posteriores de [criação pelo SDK/IPC](AVR_IPC_R07.md) e [persistência do perfil no circuito raiz](AVR_PROJETO_R07.md) avançam o caminho do editor. Seleção visual, fluxo visual de firmware e aceite Uno/Leonardo continuam pendentes; os clientes abaixo descrevem a campanha anterior com criação explícita de teste.

## Perfil e contrato

O adaptador aceita os dois descritores CPU finitos de 16 MHz, com geometria Flash/SRAM e topologia exatas. Expõe PIN/DDR/PORT em bytes e 23 nomes lógicos no 328P ou 26 no 32U4 (PBn..PFn segundo as máscaras). Não oferece aliases Arduino ou numeração de encapsulamento.

O perfil de laboratório usa fonte de saída **5 V/40 ohms**, pull-up **5 V/30 kohms** e comparação de entrada em **2,5 V**. São parâmetros funcionais explícitos, não caracterização de silício. Alimentação variável, fuses, override de cristal/reset/JTAG, mux, sincronizador/histerese e sobrecorrente não foram modelados. GPIO condicional a essas configurações não recebe aceite físico por aparecer no mapa.

As fontes usam `QemuModule::pinAnalog`; a tensão digital padrão de outros chips não muda. PIN lê o **pad aceito pelo solver**, inclusive em saída, enquanto PORT conserva o latch. Assim, pull-up carregado ou pad de saída em contenção resistiva podem ler baixo sem apagar o latch. O modelo digital isolado continua separado dessa adaptação elétrica.

Tensões de tentativas de solve ficam preparadas até `CheckedAcceptedInputs`. Candidatos com timestamp futuro são descartados quando um instante anterior é aceito; não podem reaparecer depois. Instantes aceitos retroativos e valores não finitos são recusados. O modelo de registradores desta instância usa consistentemente nanossegundos do Core como chave de ordem; o Scheduler converte o ciclo nativo para a borda correspondente.

A capacidade privada `CheckedFirmwareProfile` exige correspondência exata entre o descritor copiado do adaptador e o da imagem, antes de construir runtime ou resetar módulos. McuComponent continua sem interpretar chip ou registrador AVR. O adaptador permite outra sessão independente somente depois de runtime parado e handle efetivamente fechado. Não permite substituir CPU ativa ou aposentadoria incompleta; serviço compartilhado é recusado. Os contratos ARM permanecem próprios.

## Validação

`test_avr_gpio_core.py` recompila pelo CMake oficial o grafo comum do Core, host checked e dois clientes, em pasta isolada. O executável instalado permanece anterior. O Core **MSVC** passou em **30 cenários/60 inicializações AVR**: dois modelos, sete modos (1/1,5/2/2,5/3/Livre e troca em execução), origens 0/123456789 ns e dois cenários com provider GCC. Cada cenário faz duas cargas com Stop/Start sobre o mesmo componente/circuito. As DLLs AVR MSVC/GCC foram usadas pelo mesmo host MSVC.

O ELF próprio `avr_gpio_core.S`, sem CRT/Arduino framework, configura PB5 como saída e lê PINB com PB0 ligado a 5 V. PB5 alimenta um resistor de 1 kohm para terra:

| Verificação | Resultado exigido |
|---|---|
| PORT alto após ciclo 3 | pad carregado em aproximadamente 4,807692 V |
| PORT baixo após ciclo 10 | aproximadamente 0 V |
| Escrever um em PIN após ciclo 15 | latch alterna e a tensão volta ao nível alto |
| SRAM das três leituras | 0x21, 0x01, 0x21, incluindo entrada externa e feedback da saída |
| Stop durante laço multiciclo | leases expirados, DLL ausente e nenhuma arena/processo QEMU |
| Segunda carga | geração nova, reset dos módulos e repetição dos resultados |

As observações ocorrem um nanossegundo após as bordas previstas. O laço mantém CPU ativa até a pausa: não se usa opcode ausente como sucesso. O cliente também verifica cópia/perfil, larguras, acesso sem timestamp, pull-up/DDR/toggle, feedback baixo com PORT alto, separação preparado/aceito, descarte de candidato futuro, limites e NaN. Descritor divergente e serviço compartilhado precisam falhar com diagnóstico específico antes da primeira carga válida.

Passaram **12 cenários STM32F411** no Core reconstruído, serviço/exclusivo nos seis fatores. Provider ARM e artefatos protegidos anteriores foram verificados inalterados. Dois controles recompilam variantes do adaptador, ligadas aos objetos originais do Core: ler latch em vez de pad e aceitar candidato futuro. Ambos compilam e falham no assert semântico esperado, antes de carregar uma DLL.

[Manifesto MSVC](execucao/r07-avr-circuit-msvc/manifesto.json) e [controles](execucao/r07-avr-circuit-controls/manifesto.json) registram fontes, dependências, ferramentas, artefatos, comandos e logs. Publicam-se texto/manifestos/disassembly do fixture próprio; bibliotecas, executáveis, ELF e código de terceiros ficam fora do pacote. Os bytes novos preparados para commit foram comparados aos compilados.

## Falha de build GCC preservada

O build completo do Core GCC/Windows **falhou antes dos testes funcionais**: CrashGuard usa SEH `__try/__except` do MSVC no ramo Windows; PythonRuntime passa native_handle pthread a uma API que espera HANDLE. Os três arquivos envolvidos são iguais ao commit anterior após normalização de finais de linha; [registro GCC](execucao/r07-avr-circuit-gcc-build-failure/failure.json) conserva erros e comparação. A contenção de crashes não foi retirada.

Portanto, este marco demonstra Core MSVC com providers MSVC/GCC. O build Windows/GCC completo continua pendência de portabilidade/distribuição; os sucessos anteriores de Engine/host reduzido GCC não aprovam este alvo.

## Fronteiras abertas

Faltam fluxo de projeto/UI, aliases/roteamento das placas, mux/fuses/sincronização, fontes/controlador IRQ, timers/PWM/ADC/UART/SPI/I2C, EEPROM/Flash programável, USB, corpus Arduino, variantes finitas e comparação independente do backend. Consumidores/gráficos mistos, soak e desempenho com esta rota continuam abertos. Não se mediu throughput nem se resolveu IRQ100k. Este marco não encerra a auditoria.
