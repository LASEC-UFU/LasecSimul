# Defeitos relatados no QEMU da Espressif e o que corrigimos

Data: 15/12/2026. Escrito para quem mantém o QEMU do LasecSimul e para quem for enviar as correções à Espressif.

Em 15/12/2026 o repositório [espressif/qemu](https://github.com/espressif/qemu/issues) tinha 72 issues e PRs abertas. Conferimos todas contra o
código deles (`esp-develop`, commit `093b0c343e`, de 20/11/2026) e contra o nosso QEMU. As que atingem o ESP32 e o ESP32-S3 foram corrigidas
nos dois.

- **Para a Espressif:** [`devices/qemu-esp32/upstream/espressif-2026-12-15.mbox`](../devices/qemu-esp32/upstream/espressif-2026-12-15.mbox) tem
  41 commits, um por correção, com testes. Aplica-se com `git am --keep-cr` sobre o
  `093b0c343e` (um dos arquivos deles tem fim de linha do Windows). **Nada foi enviado ainda**; o rascunho da
  mensagem é [`mensagem-espressif.md`](../devices/qemu-esp32/upstream/mensagem-espressif.md).
- **Para nós:** as mesmas correções estão nos conjuntos de patches. As de arquivos que nenhum conjunto mudava ficam no
  [`10-espressif-fixes.patch`](../devices/qemu-esp32/patches/9.2.2/10-espressif-fixes.patch).

A suíte de testes é a deles (`tests/qtest/esp`), com os nossos casos. Antes das correções, 47 dos 75 casos falhavam no executável publicado na
v0.0.131. Agora passam os 74 que se aplicam: o do I2C fica de fora, porque o nosso I2C fala com o circuito, e não com o sensor embutido do QEMU.

## Issues e PRs corrigidas

| Nº | Defeito | Nosso QEMU antes |
|---|---|---|
| 217 (PR) | Escrever no registrador do gerador aleatório derrubava o QEMU | derrubava |
| 203 | Fonte de relógio inexistente na calibração: divisão por zero derrubava o QEMU | derrubava |
| 166 | `EE.SLCXXP.2Q` e `EE.SRCXXP.2Q` com deslocamento acima de 15 liam e gravavam fora do vetor | derrubava |
| 161 | Soma e subtração vetorial saturavam em −127, e não em −128 (e o mesmo em 16 e 32 bits) | errado |
| 162 | `EE.LDXQ.32` e `EE.STXQ.32` liam e gravavam 4 bytes antes do endereço | errado |
| 163 | Deslocamento vetorial por 32 não deslocava | errado |
| 164 | `EE.CMUL.S16` com o resultado no mesmo registrador de um operando | errado |
| 165 | Acumulação sem sinal no QACC não saturava | errado |
| 170 | Desmapear uma página da flash apagava a mesma página mapeada em outra entrada | errado |
| 188 | A cache podia ler a flash antes de a gravação chegar ao arquivo | errado no S3 |
| 213 | O bit WEL da flash ficava ligado depois de gravar ou apagar | errado |
| 153 | No S3, `assert` mostrava `<cached disabled>` no lugar do arquivo e da linha | errado |
| 209, 221 | Interrupção de tempo esgotado na UART sem nenhum byte recebido, e apagada sozinha pelo byte seguinte | errado |
| 201 | Cada byte lido da UART tirava a CPU da vez quando há contagem de instruções | errado |
| 202 | Relógios do RTC do S3 com os valores do ESP32 | errado |
| 69 | Alarme programado para um instante que já passou nunca disparava | errado no ESP32 |
| 200 | O endereço de partida do núcleo 1 do S3 sobrevivia ao reinício | errado |
| 174 | Uso de uma entrada da tabela de endereços que podia já ter sido liberada | risco |
| 204 | O firmware não conseguia mudar o relógio da CPU do S3 | já corrigido |
| 105 | Sono profundo a partir do núcleo 1 do ESP32 causava pane | já corrigido |
| 110 | Leitura I2C em partes travava na interrupção | já corrigido |
| 144 (PR fechada) | SPI descartava byte recebido conforme o valor do byte enviado | já corrigido no ESP32, errado no SPI da flash do S3 |

## Defeitos que ninguém tinha relatado

Achados ao corrigir os de cima, provados no código original deles e incluídos nos mesmos commits.

| Defeito | Efeito |
|---|---|
| Código traduzido da flash não era descartado quando a página mudava (S3) | Na segunda atualização OTA para a mesma partição, a CPU rodava em parte o programa antigo |
| Invalidar a cache do S3 não recarregava a página | Uma página mapeada continuava com o conteúdo de antes da gravação |
| Página além do fim da flash (S3) | O firmware fazia o QEMU gravar fora da própria memória |
| Tamanho da transferência SPI sem limite | O mesmo, com mais de 64 bytes |
| Escrever a palavra baixa de um alarme zerava a alta (ESP32) | Alarme acima de 2³² contagens nunca disparava: 107 s a 40 MHz, 71 min a 1 MHz |
| Temporizadores do ESP32 não zeravam no reinício do chip | Contagem e interrupção sobravam da execução anterior |
| Temporizador FRC com divisor 16 ou 256 | Contava na velocidade errada |
| `EE.LD.ACCX.IP` perdia o sinal do acumulador | Depois de uma troca de tarefa, um acumulador negativo virava um positivo enorme |
| `EE.SRS.ACCX` truncava em vez de saturar | Resultado errado acima de 32 bits |
| Instruções vetoriais depois de `SSL` usavam 32 − SAR | Resultado errado só quando as duas caíam no mesmo bloco traduzido |
| Seletor 3 do relógio lento e da frequência da CPU do ESP32 | Leitura fora da tabela |

Estes já estavam corrigidos no nosso QEMU e vão para a Espressif agora: canal de DMA tomado de outro periférico, relógio do sistema do S3 atrasando
a cada leitura, alarme periódico atrasando um pouco por período, contador do ESP32 saltando na troca de relógio, leitura do eFuse de 100 ms e o
travamento do ponto de observação mascarado (ver [docs/72](72-velocidade-esp32-circuito.md), seção 7).

## As que não mudam nada aqui

| Nº | Motivo |
|---|---|
| 145 | `htimedelta` é um registrador do RISC-V. O GDB lê todos os registradores dos nossos dois chips sem erro |
| 102, 123, 158, 215, 89, 127 | Só ESP32-C3, C6, P4 e outros RISC-V |
| 182, 183, 211, 212, 216 | Desempenho da cache e relógio da UART: o nosso já resolve de outro jeito |
| 191, 193, 195, 125 | Já corrigidas no código atual deles |
| 172 | Interrupção de temporizador em Rust: o registrador que faltava já existe no código atual |
| 218, 219 | Sono leve do S3: temos modelo próprio |
| 147, 157, 173, 80, 214 | Recursos novos. CAN, USB e ponto de acesso Wi-Fi já temos, com implementação própria |
| 87 | Bluetooth: está no nosso plano como estudo |
| 52, 37, 41, 43, 108, 115, 128, 134, 135, 143 | Pedidos de recurso, documentação ou dúvidas de uso |
| 97, 131, 146, 156 | Instalação e pacotes deles |
| 38, 49, 84, 85, 88, 99, 138, 139 | Antigas, sem informação para reproduzir. A mensagem que faltava na 99 aparece com a correção da 153 |
| 82, 151 | Uma imagem criptografada fora do QEMU dá partida. Falta testar junto com Secure Boot |
| 220 | Ver abaixo |

**220, licença das ROMs.** A issue pergunta se as imagens da ROM (`esp32-v3-rom.bin`, `esp32s3_rev0_rom.bin`) podem ser redistribuídas. Nós as
distribuímos na extensão. Ainda não há resposta da Espressif; é preciso acompanhar.

## De onde vêm os valores esperados dos testes

Das medições em placa real anexadas às issues, quando existem, ou do pseudocódigo do manual técnico do ESP32-S3, capítulo 1. Onde os dois divergem
vale a placa: num deslocamento por 32, o manual não prevê o que o chip faz.

Os casos não medidos em placa, e que seguem por semelhança, estão ditos nos commits: deslocamento acima de 32, e `EE.VMUL` de 16 bits e
`EE.CMUL.S16` com deslocamento 32.

## Rodar os testes

```powershell
npm run build:qemu:windows       # compila também a suíte
python scripts/qemu.py models build/qemu/windows/dist/qemu-system-xtensa.exe
```

`qemu.py test`, a aceitação, começa por eles. Cada caso roda num processo próprio, porque uma afirmação falsa encerra o processo inteiro.

Para rodar um caso à mão, no Git Bash, ponha `MSYS2_ARG_CONV_EXCL='*'` antes: sem isso ele troca o nome do caso por um caminho de disco e nenhum caso
roda, sem erro.
