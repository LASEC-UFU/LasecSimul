# Execução limitada Xtensa — R06

## Resultado e escopo

A primitiva interna `engine/cpu/tcg/xtensa_run.c` compõe PC, contadores e
motivos de parada sobre o TCG Xtensa existente, com perfis nativos `esp32`
(LX6) e `esp32s3` (LX7). Reutiliza `prepared_run`, `host_io` e `exit_gate`;
não reimplementa o tradutor nem adapta o runner ARM por mudança de nome.

Passaram quatro processos: núcleo 0 e núcleo 1 de cada chip, separadamente.
Cada processo executou 201.388 unidades do icount, dez orçamentos
`0, 1, 2, 3, 7, 31, 255, 65535, 65536, 70001`, breakpoint, passo único,
duas leituras e duas escritas MMIO, saída pedida por outra thread, retomada
após saída MMIO e WAITI. C e Python conferem PC/registrador por instrução
do programa próprio e os quatro ciclos MMIO: 201376, 201378, 201384, 201386.
O maior orçamento concedido e consumido foi 70.001 em cada processo.

Seis controles negativos (três por chip, núcleo 0) substituem contagem,
SLEEP ou STEP incorretamente e precisam falhar na asserção correspondente.
Todos foram detectados. Um executor de teste devolve EXCP_ATOMIC sem executar
guest: comprova somente que uma exceção ainda não resolvida conserva
`has_stop=false` e não consome o pedido de saída. Não comprova execução
atômica de firmware Xtensa.

Manifesto, comandos e logs: [execucao/r06-xtensa-run/manifesto.json](execucao/r06-xtensa-run/manifesto.json).

## Contrato implementado

- Inicialização em storage novo, CPU dona, BQL adquirido e CPU parada;
  perfil diferente de esp32/esp32s3 é recusado pelo código.
- Execução na thread dona fora do BQL, entre o prepare/process nativos.
  Não amplia o limite preparado pelo scheduler. Zero não chama o executor.
- Contextos inválidos preservam resultados e contadores. O teste inclui
  chamada de run por outra thread e pedido de saída aceito dessa thread.
- MMIO usa o contador local, índice desde zero, com callbacks reais no TCG.
  Uma leitura pode pedir saída antes da escrita; a retomada não repete a leitura.
- Breakpoint e passo único retornam os motivos públicos correspondentes.
  Watchpoint possui classificação no código, mas não foi ensaiado nesta campanha.
- WAITI retorna SLEEP sem cobrar instruções futuras. RUNSTALL também pode
  causar sono; o runner não limpa nenhum dos dois estados.
- Exceções sem classificação pública retornam serviço nativo explícito.
  Não existe resolução de EXCP_ATOMIC nesta primitiva.
- O chamador fecha, drena e desanexa o gate de saída antes de soltar CPU/IO.
  Isso não comprova teardown dos demais produtores nativos.

As unidades são as do icount, com instruções contadas separadamente.
**Não são ciclos físicos certificados do LX6/LX7.** O par prepare/process e
os timers continuam sendo fornecidos pelo runtime QEMU de referência.

## Falhas encontradas durante a implementação

O primeiro fixture pressupunha que RUNSTALL impediria até a entrada no
executor do outro núcleo. O laço RR pode chamá-lo para observar o estado
halted. O fixture agora conserva essa chamada nativa e verifica que o PC
do núcleo não selecionado permanece parado.

Ao ampliar a depuração, o fixture encaminhou EXCP_DEBUG ao laço RR legado
depois de consumir a parada. Como não havia servidor GDB aberto, houve
acesso inválido em `gdb_get_cpu_pid`, chamado por `cpu_handle_guest_debug`.
A pilha foi obtida com GDB no processo isolado. O fixture passou a consumir
EXCP_DEBUG e devolver EXCP_INTERRUPT ao RR, mantendo o resultado público
verificado e o process_data correspondente. O runner continua preservando
a exceção bruta. Os logs diagnósticos são arquivados separadamente;
as tentativas anteriores não são contadas como aceite.

## Reprodução e preservação

```powershell
python engine/integration/qemu-static/test_tcg_xtensa_run.py --build build/qemu/windows/out --toolchain C:/SourceCode/esp-idf-tools/tools/xtensa-esp-elf/esp-14.2.0_20260121/xtensa-esp-elf/bin --output <pasta-nova>
```

O script exige pasta nova e compila sequencialmente cinco unidades próprias.
Troca o main apenas na resposta de link de um executável privado e intercepta
a entrada de execução, que chama o TCG real. As ROMs existentes são lidas
para construir a máquina de referência; o teste instala seu programa em IRAM
antes de rodar. Isso **não é um ensaio de boot pela ROM**.

Os hashes de objetos, executável, arquivos de build, bibliotecas e respostas
de link originais são conferidos antes/depois. O relatório também vincula
fontes próprios, ferramentas, ROMs lidas e dependências das novas compilações.
Não se roda Ninja/CMake no build de referência. O arquivo de evidência contém
somente texto/JSON, sem EXEs, DLLs, objetos, ROMs ou logs privados do PC.

## Próximas entregas exigidas pela auditoria

R06 permanece aberto. Esta entrega não registra `tcg-xtensa` na API checked
nem faz o Core iniciar ESP32 por esse caminho. Faltam criar o grafo Xtensa
sem a placa legada, ligar ciclo de vida/owner/fechamento, validar o contrato
de registradores e mapas por arquitetura, conectar a API checked e o Core,
modelar boot/ROM/Flash/cache/aliases e periféricos, IRQ/wakeup e intercore,
executar ambos os núcleos com ordenação/relógios determinísticos e rodar
corpus ESP-IDF próprio para LX6 e LX7. O controle de velocidade global e
as fronteiras de FPGA/CLP/gráficos continuam sendo requisitos dessa integração.

O executável de ensaio reutiliza objetos nativos da referência e sua máquina
completa. Não mede redução de tamanho, throughput, 1x–3x/Livre, ausência de
GPL, distribuição reconstruível nem equivalência integral dos chips.

## Continuação: grafo próprio

O [grafo Xtensa sem placa legada](GRAFO_XTENSA_R06.md) acrescenta CPU/clock/
memória privados, estado TIE S3 e IRQ externa após WAITI, em uma campanha
posterior. Os números desta página continuam sendo os da primeira primitiva;
o documento novo registra os resultados atuais e os limites de ciclo de vida.
