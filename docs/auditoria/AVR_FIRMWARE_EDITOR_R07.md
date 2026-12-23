# Seleção e carga de firmware AVR no editor — R07 parcial

Atualização posterior: [inserção visual do laboratório AVR](AVR_INSERCAO_VISUAL_R07.md) acrescenta a ação da paleta/Command Palette, inspeção fria de modelo/pinos, símbolo próprio e teste renderizado. O carregador também foi ensaiado com o executável oficial isolado; as limitações de interface abaixo descrevem a etapa anterior.

O perfil raiz `mcu.checked` agora aparece como MCU no menu de contexto do esquemático e usa **Carregar firmware** para selecionar ELF/BIN. Quando falta um provider local, o diálogo pede sua DLL e grava o caminho na configuração de máquina `lasecsimul.lqemu.avrProviderPath`. O projeto conserva descritor, pinos e firmware; não incorpora o caminho da DLL. Selecionar ou abrir o projeto não executa a CPU.

O Run com um perfil checked abre a execução com `startPaused`, carrega os firmwares e prepara FPGA/condições de pausa antes de retomar o Core. Assim, a carga AVR começa no tempo virtual zero. A rota usa `loadCheckedMcuFirmware` e backend `lqemu` explícito. Perfil/arquivo/provider inválido é diagnosticado; não há fallback para o executável QEMU. A escolha de novo firmware checked durante execução ou pausa pede Stop, de acordo com a capacidade atual do Core. GDB não é oferecido no menu checked e o comando de depuração também recusa esse backend antes de iniciar ferramentas.

O fluxo de Save/Save As relativiza também o firmware checked. Ao carregar, caminhos relativos são resolvidos a partir da pasta do projeto, como o descritor. Não há autoload de código nativo na abertura: a carga ocorre no Run solicitado pelo usuário.

## Identidade e cache

`getExecutionIdentity` consulta a identidade ativa sob o mutex de controle já usado por Begin/Stop, sem tomar o mutex do Scheduler ou avançar a CPU. Retorna o uint64 como texto e zero após Stop; pausa/resume preservam o valor. O CoreClient expõe essa consulta.

O cache checked pertence à conexão CoreClient, ao componente e à **execução ativa**, com hashes de conteúdo e caminhos do firmware, descritor e DLL. Um novo Start depois de Stop carrega outro binding mesmo se o componente e os arquivos forem os mesmos. Repetir a preparação na mesma execução não recarrega a CPU. Alterar um desses arquivos na execução ativa produz diagnóstico para parar antes de recarregar. Falha nativa ou divergência da identidade devolvida não alimenta o cache. O cache legado QEMU continua com seu contrato anterior de mtime/tamanho.

## Validação

O teste headless da extensão substitui somente a superfície VS Code e conversa com um IPC mock. Verifica seleção/cancelamento, formato, configuração local sem DLL no projeto, perfil sem metadados na paleta, firmware ausente, cache, alteração de conteúdo com mesmo tamanho/mtime, Stop/Start, identidade uint64 acima da precisão de Number, recusas/falhas e regressão do carregador/cache legado. Também passaram compilação host/Webview/laboratório, serializer e quatro fixtures anteriores, conversores reais do editor, 16 testes CoreClient, 18 do esquemático e 13 de velocidade/controlador.

A campanha nativa de Core repetiu **60 inicializações AVR pelo circuito**, **32 pelo IPC** e **12 cenários F411**. O IPC exige identidade zero antes/depois da execução, correspondência com a carga nativa, tempo zero durante `startPaused` e identidade estável na pausa. O build incremental recompilou as dependências da alteração de identidade; a adição do modo servidor ao teste recompilou/religou somente esse cliente. Não se alega novo build limpo completo.

O ensaio TypeScript/Core real usa o carregador, conversores, fila de inserção, CoreClient/CoreProcess e DLLs verdadeiros. Um modo `--pipe` no cliente nativo de teste inicia o CoreApplication com o grafo comum oficial, sem fábricas substitutas. Esse executável não é o main de produção nem altera o Core instalado. Somente VS Code é substituído; registradores, CPU, solver, fios e protocolo são reais.

Passaram **16 cenários/32 inicializações nativas adicionais**, com dois modelos, fatores 1/1,5/2/2,5/3/Livre e troca durante execução, mais dois casos de provider GCC no host MSVC. Cada cenário salva/reabre o perfil com caminho Unicode, cria o circuito PB0→5 V e PB5→1 kohm→terra pelo fluxo real, inicia pausado, verifica duas preparações sem recarga, executa o ELF próprio e exige aproximadamente **4,807692 V** em PB5. Alterar o firmware durante pausa deve falhar antes de outra carga, com o tempo virtual preservado. Stop/Start conserva o componente, exige identidade nova/geração crescente e repete a execução; shutdown termina com código zero.

Os arquivos de provider, firmware de referência e artefatos protegidos foram conferidos inalterados ao fim. Os hashes de fontes preparados para commit correspondem aos compilados. Não houve medição de throughput ou aceite de todos os produtores mistos.

- [Core: manifesto e logs](execucao/r07-avr-firmware-core/manifesto.json).
- [Extensão: manifesto e logs](execucao/r07-avr-firmware-client/manifesto.json).
- [Carregador da extensão com Core real](execucao/r07-avr-firmware-native/manifesto.json).

Para reproduzir, `test_avr_editor_client.py --output <pasta-nova>` compila a extensão e executa os testes de firmware, serializer, conversores, CoreClient, esquemático e velocidade. A opção `--reuse-compiled <manifesto-aceito>` evita compilar novamente apenas quando todos os fontes, ferramentas e JS compilados correspondem aos hashes aceitos; os testes rodam outra vez e o manifesto declara o reaproveitamento. A campanha publicada usou esse reaproveitamento sobre o build completo imediatamente anterior, preservado junto à evidência.

`test_avr_gpio_core.py --ipc` prepara a campanha nativa e os fixtures; `test_avr_editor_core.py --native <pasta-nativa> --client <manifesto-client> --output <pasta-nova>` exige os manifests aceitos, incluindo hashes dos JS compilados em `artifacts`, e executa a matriz real. Comandos exatos estão nos manifests. Os runners exigem as dependências/toolchains já instaladas; não fecham o provisionamento de R02. Só texto, hashes e disassembly do fixture próprio foram publicados.

## Gates restantes

O código do menu e do Run foi compilado e seus componentes foram ensaiados de forma headless; não houve interação visual com uma janela VS Code nesta campanha. A inserção/configuração visual do perfil ainda falta, assim como suporte checked em subcircuitos/Dashboard. A DLL continua sendo provisionada no ambiente, não um pacote público reconstruível entregue ao usuário.

Este é o mesmo laboratório GPIO parcial: não certifica Uno/Leonardo, Arduino core, ISA/periféricos completos, fuses/mux/placas ou GDB. Xtensa/LX6/LX7, Due, demais gates F411, IRQ100k, velocidades globais/áudio/consumidores, soak e distribuição/licenças permanecem no objetivo integral da auditoria.
