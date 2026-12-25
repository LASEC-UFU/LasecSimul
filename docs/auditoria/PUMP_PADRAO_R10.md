# Rearme sem trabalho habilitado no perfil exclusivo

Continuação posterior: a [elisão no serviço de um core](PUMP_SERVICO_R10.md)
amplia o guarda para épocas com exatamente um slot. O texto e os resultados
abaixo conservam a promoção anterior do perfil exclusivo; coortes com dois
slots continuam sem esse atalho.

O Scheduler checked passa a dispensar por padrão o pump que apenas
reencontraria orçamento zero depois de uma instrução por orçamento. A
alteração aplica-se ao perfil exclusivo contínuo. Serviço/coortes e a
admissão/conclusão planejada AVR conservam seus caminhos.

`LASECSIMUL_LQEMU_SKIP_EMPTY_PUMP=0` seleciona explicitamente o caminho
anterior; `1` seleciona a elisão. Sem a variável, a elisão fica habilitada.
Outros valores conservam o comportamento anterior de não habilitar a opção.

## Fronteiras preservadas

O guarda corrigido na [ordem dos observadores](ORDEM_OBSERVADORES_R04.md)
continua exigindo que não exista qualquer evento, inclusive quiet, devido
no instante atual. Também exige borda concluída igual ao tempo aceito,
execução contínua, retorno normal por orçamento e ausência de término,
erro ou trabalho pendente da placa. MMIO mantém o rearme anterior.

Não há aumento de grant, alteração de frequência guest, arredondamento de
timestamp, descarte de dados ou mudança da resolução virtual. A correção
de [EXIT sem progresso](HOST_EXIT_ORDEM_R04.md) permanece no código atual.
A promoção muda somente a seleção padrão do guarda já existente.

## Aceite funcional atual

A nova matriz executa três modos no mesmo binário: desligado, ligado e
variável ausente. GCC/MSVC, clocks de 16/12 MHz, origens 0/123456789 ns e
os seis fatores são combinados com observadores comuns/settled, Stop no
progresso, Stop enfileirado e pedidos reais de outra thread em preparação,
progresso, leitura MMIO e WFI.

Passaram 384 cenários, 1.152 processos. Os traces completos coincidem nos
três modos; cada processo verifica ciclos, instruções, PC/registradores,
instante de Stop, rejeição de acesso por thread estrangeira quando aplicável,
fechamento na thread dona e liberação dos buffers. Os contadores de eventos
e passos do modo padrão coincidem com o modo ligado em todos os cenários.
No exemplo de Stop por progresso a 16 MHz, são 34 eventos/33 passos com a
opção desligada e 19/18 nos modos ligado e padrão. Esses contadores são de
um fixture finito, não um benchmark de throughput.

Quatro controles negativos, GCC/MSVC nos modos ligado e padrão, removem
somente o despertar de `requestStop()`. Todos são recusados pelo instante
incorreto de parada. O modo desligado continua passando no mesmo binário
deliberadamente incorreto. Isso verifica a capacidade de detectar esse
defeito, sem substituir exploração de todas as corridas possíveis.

O Core foi recomposto em diretório novo e passou em 168 processos Xtensa
LX6/LX7, incluindo GPIO/matriz/IRQ, e 280 regressões ARM/AVR/áudio/IPC.
Somente um dos 80 objetos comuns mudou. Os builds aceitos e os provedores
nativos permaneceram intactos. As compilações usaram no máximo dois jobs.

## Medição de desempenho

O runner IRQ foi atualizado para conferir o conjunto real de 80 objetos
do alvo disponível, além dos hashes de fontes, artefatos, ferramentas e
da composição nativa. A seleção de idle e de elisão é explícita; variáveis
de testes herdadas são removidas. O firmware próprio conta cada IRQ TIM2
em SRAM e verifica IPSR=44; o controle com incremento duplicado deve falhar.

Antes da promoção, uma referência de sete repetições por frequência, com
500 ms virtuais medidos após 100 ms de aquecimento, registrou medianas de
22,56196x a 1 kHz, 2,66262x a 10 kHz e 0,26420x a 100 kHz. Essa referência
usa a composição anterior e não é usada para calcular ganho entre binários.

A comparação da promoção alterna explicitamente desligado/ligado no mesmo
executável, ELF, descritor e DLL, em 14 pares por frequência. A medição não
tem profiling nem compilações/campanhas concorrentes. Dois diagnósticos
separados medem a quantidade de eventos. Owner fixado na CPU lógica 4,
afinidade restaurada e plano de energia preservado; frequência efetiva e
toda interferência externa do host não são controladas.

| IRQ | Desligada | Ligada / novo padrão | Razão das medianas | Pares mais rápidos |
|---|---:|---:|---:|---:|
| 1 kHz | 22,75266x | 24,63933x | +8,29% | 14/14 |
| 10 kHz | 2,60084x | 2,88866x | +11,07% | 14/14 |
| 100 kHz | 0,256635x | 0,289351x | +12,75% | 12/14 |

São 84 janelas medidas: 1 s virtual a 1 kHz, 500 ms a 10 kHz e 100 ms
a 100 kHz, após 100 ms virtuais de aquecimento por processo. Todas exigem
contagem exata de IRQs e restauração da afinidade. Os diagnósticos separados
registram 260.002 eventos/250.002 passos no modo desligado e
160.002 eventos/150.002 passos no ligado.

A 100 kHz, o intervalo observado foi 0,21613–0,30248x desligado e
0,24602–0,32895x ligado. Dois pares foram mais lentos com a otimização;
as razões individuais ligada/desligada variaram de 0,9522 a 1,3360.
Todos permanecem publicados. Os resultados sustentam a redução de trabalho
neste recorte, mas não demonstram taxa sustentada para firmware arbitrário,
todos os PCs ou outras famílias.

Os resultados e a dispersão estão no
[manifesto](execucao/r10-pump-padrao/manifesto.json). O
[arquivo textual](execucao/r10-pump-padrao/evidencia-texto.zip) conserva
comandos, logs, fontes próprias e hashes. Não contém DLL/ELF/objeto/ROM,
áudio ou logs privados de diagnóstico do computador.

## Limites e continuidade

O benefício desta entrega é remover trabalho administrativo redundante
com o comportamento funcional verificado na composição atual. Os fatores
continuam sendo pedidos de pacing, e Livre remove a espera de parede sem
suprimir eventos. O caminho anterior permanece selecionável para comparação
e recuperação. Isso não resolve IRQ100k em tempo real, a comparação causal
com 1,11x/1,71x históricos ou capacidade sustentada universal de 3x.

Permanecem no objetivo completo: boot/ESP-IDF, sete famílias/periféricos e
placas completos, precisão e comparação física, áudio misto e velocidades
sustentadas com consumidores, soak/RSS, restart/unload/rollback e distribuição
recompilável com suas fontes/licenças. A meta integral continua ativa.
