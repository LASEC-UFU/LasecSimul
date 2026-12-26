# TB unitário na receita ARM e no runtime de desenvolvimento

## Alteração de produto

O [experimento privado](TB_UNITARIO_IRQ_R10.md) identificou ganho em grants
de uma instrução. Esta etapa incorpora ao `arm_slice.c` exatamente o fonte
medido: pede um TB de uma instrução quando o executor é `tcg_cpu_exec`, o
orçamento nativo é positivo e não existe override pendente. Conserva os
flags de `curr_cflags` e retira sua dica quando ela não foi consumida.

Continuam ativos decrementer, preparação/fechamento de icount, trabalho
pendente, interrupções, exceções, depuração, MMIO e invalidação. Não há
mudança de grants, frequência, Scheduler ou formato público de snapshot.
A alteração não autoriza execução em tempo virtual futuro.

## Receita fechada e reconstrução

O perfil v8 aplica um delta em `arm_slice.c` sobre o perfil numérico v7,
conservando **37 payloads próprios**. A preparação exige igualdade byte
a byte entre o produto, o candidato publicado e a transformação do fonte
herdado. O carregador aceita somente o perfil revisado e verifica a cadeia
de pais, os payloads e seus hashes.

SHA-256 do perfil:
`ce512312dde02706808f97258223289e912bf17faa0674abdd86fc39236ede7d`.

O manifesto do pacote relocável inventaria **1.735 arquivos** e congela
os seis carregadores de perfil, o driver e o launcher. SHA-256 do manifesto:
`3779e769c23d15d7cc154f2776bf56cc5e5487dcca19dd18df0c2dcc144e4a94`.
SDK e fontes de configuração continuam explícitos e externos ao pacote.

A entrada empacotada reconstruiu **722/722 unidades novas**, com um
compilador e **nenhum objeto reutilizado**, sobre **2.178 dependências**.
Configuração e geração foram executadas novamente. A verificação passou
nos seis headers, 2.090 descritores de compilação, 287 comandos de geração,
632 outputs requeridos e 1.427 grafos de decoder. Os 205 exports/ordinais,
imports e recursos permanecem iguais aos do Native v7. A DLL normal não
contém os hooks dos testes de guardas ou dos produtores diagnósticos.

SHA-256 da DLL reconstruída:
`2581cc0caedc0e040a8418d2de146d5a6d856c5f37efcf43409d761a72abb403`.

Passaram **oito recusas do perfil v8**, **oito do perfil v7** e **quinze
do pacote relocável**, antes de qualquer compilador e sem modificar os
pacotes aceitos. A conferência do build usa o caminho exato do manifesto
executado no pacote, além de seu conteúdo; outra cópia idêntica não basta
para validar a tabela de inputs daquele build.

## Aceitação da composição

A sequência `accept_unit_tb_runtime.py` recompõe o Main e os clientes de
IRQ, executa corpus, guardas e sessão Cortex-M3, termina as compilações e
só então inicia throughput. Depois prepara o runtime e valida o editor
antes/depois de colocar Main e DLL juntos. Cada etapa registra comando,
PID, início, término, log e recibo. Uma falha interrompe a sequência.

As **onze etapas passaram**. O Main foi recomposto de cópia de cache de
desenvolvimento, com 132 tarefas de build e um compilador. Não é build
limpo de CI. Os clientes de IRQ foram ligados ao grafo desse Main; o
fingerprint anterior cobria também o `arm_slice.c` e já não representava
o fonte atual.

Passaram **232 processos funcionais**, comparando estados e RAM completa
com o replay aceito do Native v7: 160 de checkpoint/prefixo, 66 de laço e
seis de save/load. As comparações de laço conservam os 17 registradores e
cinco campos do relógio. Outros **oito processos GCC/MSVC** executam o
cliente público com chamadas normais e unitárias, contra v7 e v8. A
variante unitária também solicita saída antes da primeira instrução,
exigindo zero ciclos e preservação do contador.

Quatro DLLs diagnósticas privadas, com uma unidade nova e 721 objetos
conferidos por variante, exercitam os três limites da dica:

- override já pendente: injeta uma contagem própria com NO_GOTO_TB e exige
  que o produtor conserve esse override;
- executor alternativo: usa um wrapper real de `tcg_cpu_exec` e exige que
  a dica não seja instalada para outro ponteiro de função;
- saída sem instrução: confirma a retirada da dica não consumida após um
  pedido real de saída com grant unitário.

Passaram **seis processos positivos** GCC/MSVC. Outros **seis** detectaram
três variantes deliberadamente quebradas: sem a guarda do override, sem
a guarda do executor ou sem a limpeza. Exigem marcador específico e
saída 97. Esses hooks não estão na DLL normal.

O mesmo Native v8 passou em **48 processos Cortex-M3/SAM3X**, totalizando
**96 épocas**. A matriz cruza GCC/MSVC, 4/12/84 MHz, ELF/binário, sessão
exclusiva/serviço e dono na thread principal/worker. Confere os quatro
casos de recusa do perfil, mapas retirados e fechamento terminal. Não
certifica Arduino Due completo, snapshot M3, restart do runtime ou
fidelidade de ciclos de silício.

## IRQ a 100 kHz no artefato reconstruído

Depois de terminar todos os builds, passaram **56 janelas não perfiladas**,
em 14 pares por backend, alternando ordem. Foram 100 ms virtuais de
warmup e 100 ms medidos, 10.000 IRQs medidas, fator Livre, relógio racional
e owner no CPU 4. Capturas/diagnósticos ficaram fora do throughput.

| Backend | Mediana pareada v8/v7 | Pares mais rápidos | v7, medianas das metades | v8, medianas das metades |
|---|---:|---:|---:|---:|
| Exclusivo | 1,0711 | 11/14 | 0,2844x / 0,2842x | 0,3052x / 0,3034x |
| Serviço | 1,0759 | 12/14 | 0,2927x / 0,2918x | 0,3151x / 0,3146x |

As razões por par ficaram em 0,845–1,088 no exclusivo e 0,961–1,093 no
serviço. O ganho de aproximadamente **7%** do protótipo se repetiu no
build completo. Ainda é aproximadamente **0,30–0,315x**, abaixo de 1,00x:
não encerra a regressão nem demonstra os fatores maiores nesta carga.

Quatro traces completos de MMIO e quatro estados de RAM warmup/final
coincidiram entre provedores/backends; os quatro controles de firmware
incorreto e os controles do comparador foram recusados. Cada trace tem
20.006 escritas Core: sete de configuração e 19.999 limpezas TIM2_SR,
separadas por 10.000 ns. Os acessos NVIC internos não estão nesse trace.

## Runtime local e editor

A pasta local versionada é
`build/lqemu-dev/f411-main-v8-2581cc0caedc-19ecc2c2`:

| Arquivo | SHA-256 |
|---|---|
| `lasecsimul-core.exe` | `888b3ab5403075e1c54765846708089d6f516000329ae9bb84b59fd4184997f3` |
| `lqemu-cpu-arm.dll` | `2581cc0caedc0e040a8418d2de146d5a6d856c5f37efcf43409d761a72abb403` |
| `runtime.json` | `71b3ecf378c525d626472581f2f7408fded089a955a056d463a32640a1741527` |

O fechamento de imports e a execução passaram sem SDK no PATH. Continuam
necessários os runtimes do Windows presentes nesta máquina, incluindo
MSVC para o Main. Isso não certifica outra instalação do Windows.

O fluxo IPC/editor passou antes/depois de colocar os dois binários juntos.
**Cada disposição** passou sete processos positivos e um negativo, com
28 épocas. O layout final conserva 8.414 linhas digitais e 8.414 linhas
analógicas por canal, com históricos iguais à referência em Livre,
1,00x, 1,50x, 2,00x, 2,50x, 3,00x e troca de fator. A superfície VS Code
continua simulada; o JavaScript compilado foi reutilizado com todos os
inputs/outputs TypeScript conferidos. Isso não mede sustentação de 3,00x.

O caminho validado para a configuração de máquina existente
`lasecsimul.lqemu.stm32f411ProviderPath` é
`C:\SourceCode\LasecSimul\build\lqemu-dev\f411-main-v8-2581cc0caedc-19ecc2c2\lqemu-cpu-arm.dll`.
Não se alterou essa preferência global nem se embutiu caminho da máquina
no projeto portátil. É um bundle de desenvolvimento local.

## Publicação e leitura independente

O [manifesto](execucao/r10-unit-tb-recipe/manifesto.json) e seu
`evidencia-texto.zip` contêm **1.193 entradas textuais**: recibos e logs
do build completo, configuração/geração, grafo de aceitação, referências,
estados, RAM completa em hex deduplicado, perfil e fontes próprios
selecionados. SHA-256 do ZIP:
`351c1f3f669891c0bae7c0e8543242685e29ba474bfca0008ac4bd429f618406`.

O publicador verifica estritamente os inputs/artefatos da campanha nova.
As referências descrevem revisões históricas; seus recibos exatos são
ligados pelo replay/editor novos e todos os seus artefatos são conferidos.
Os 25 inputs do editor histórico que diferem do checkout atual ficam
explicitamente registrados como diferenças históricas no manifesto,
sem tratá-los como o fonte atual.

O leitor independente verifica as compilações/recibos, os 232 estados,
os 56 resultados de throughput com seus logs, MMIO/RAM, guardas, sessão
M3 e históricos do editor sem carregar uma DLL ou executar código do ZIP.
Dois controles alteram um registrador e uma fase de clock, recalculando
os hashes dos estados, recibos transitivos e arquivo. Ambos foram
recusados por divergência da referência; seu [recibo](execucao/r10-unit-tb-recipe/verificacao-evidencia.json)
acompanha a entrega.

```powershell
python -B engine/integration/qemu-static/verify_unit_tb_runtime_evidence.py docs/auditoria/execucao/r10-unit-tb-recipe
```

Executáveis/DLLs permanecem fora do Git, em `build/`. A publicação não
inclui corpos do SDK/QEMU, configurações da máquina ou logs do PC.

## Gates restantes

Mesmo após o aceite desta composição, a auditoria completa exige corrigir
o limite de desempenho da IRQ100k, certificar reserva/aceitação temporal
para lotes reais, sustentar fatores e Livre nas diferentes plataformas e
concluir hardware/corpus, interface real, soak/RSS, CI e distribuição com
fontes/licenças correspondentes. Um pacote Native reconstruído localmente
não conclui esses gates. A configuração global da máquina permanece
inalterada durante esta campanha.
