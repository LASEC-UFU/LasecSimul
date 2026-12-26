# Barreira de memória nos helpers de exceção — R10

O diagnóstico anterior encontrou um caminho que não passava pela barreira
de MMIO das instruções traduzidas: empilhamento e busca de vetor usam
operações `address_space_*` nos helpers ARM. No ensaio com stack em MMIO,
a execução privada chegava a lockup guest em vez de sinalizar a barreira.
Isso impedia usar esse ensaio como prova do rollback de exceções.

A composição experimental agora protege cinco operações desse helper:
escrita e leitura de stack, busca de vetor, leitura de meia instrução e
leitura de stack SG. A chamada ocorre antes da operação de memória,
sem saltar para fora de uma região de despacho que já adquiriu seus
guards. A mudança permanece no perfil experimental de checkpoint; não
altera o provedor padrão nem os grants do driver.

Durante um checkpoint, somente um acesso inteiramente contido em backing
direto capturado pode passar. MMIO, faixa desconhecida e acesso que cruza
o limite de uma região param conservadoramente. Acesso sem checkpoint e
CPU diferente não recebem essa restrição. O critério pode recusar backing
legítimo que não pertença à captura; o fallback continua sendo aborto e
execução normal, sem inventar sucesso para o acesso.

O caminho de helper marca a barreira sem endereço de retorno de instrução.
Assim, o commit de prefixo não trata um frame parcialmente escrito como
uma instrução Thumb simples concluída. Tanto a resolução v1 quanto o
commit de prefixo v2 recusam retenção nesse ponto, preservando o escopo
para aborto. A memória já escrita no frame é recuperada pela captura.

## Validação e composição

A campanha final `campaign-v2` passou em 208 processos GCC/MSVC:

- os 194 casos do aceite de prefixo anterior;
- 12 casos novos: stack em MMIO, frame dividido entre RAM e MMIO e vetor
  em MMIO, nas APIs v1/v2 e nos dois compiladores;
- dois controles negativos que retiram as cinco chamadas e exigem a
  reprodução do lockup e a falha do teste da barreira.

Nos casos positivos, nenhum callback MMIO é executado. O teste misto
confere que houve escrita privada na RAM antes da barreira. O aborto
recupera RAM inteira, 16 registradores mais xPSR e tempo/fase, preserva o
pedido de saída, permite reset e encerra com RCU drenado e thread terminada.
Isso cobre os três cenários indicados; não certifica toda exceção, lazy
stacking de FPU, retorno de exceção em MMIO ou os caminhos ARMv8/SG.

A base recompila cinco unidades nativas e reutiliza 717 objetos verificados.
A quinta unidade é o helper de exceções; as outras quatro são as da
composição de prefixo. O runner exige os cinco pontos textuais exatos da
revisão congelada e confere as dependências reais antes de compilar.
Mantêm-se 205 exports/ordinais e os imports anteriores. Variantes alteram
somente a unidade necessária, com um compilador por campanha e máximo
global de dois compiladores.

O main oficial é reconstruído a partir do cache anterior sem promovê-lo
a build limpo. A regressão dos gráficos repete 32 épocas/18 processos e
exige os mesmos históricos digitais/analógicos do aceite anterior. Fontes
próprias, metadados e logs funcionais estão no
[manifesto](execucao/r10-checkpoint-helper/manifesto.json). DLLs, corpos
externos do helper/SDK, stdout de compiladores e logs privados do PC
ficam fora do pacote.

Foram publicadas 268 entradas textuais. SHA-256 do arquivo:
`1e013c31530e4c4e9cb0ecaedac7d414e341aa1741cac5e33b8a242e21b31cfe`.

A primeira campanha foi diagnóstica: os casos novos passaram, mas o
runner foi ampliado enquanto ela rodava, invalidando seu hash de entrada.
Ela não é aceite. A campanha v2 recompõe e executa a matriz final com
entradas estáveis.

## Escopo da meta

Esta correção fecha uma fronteira necessária de segurança do checkpoint.
Não implementa reserva integral do domínio contínuo, aceitação atômica
de tempo no Scheduler ou execução em lotes no driver. Não houve benchmark
de throughput ou correção demonstrada de IRQ100k. Permanecem os gates
de plataformas/fidelidade, lifecycle, velocidades globais/FPGA/CLP/áudio/
gráficos, RSS/soak e SDK/fontes/notices/CI/distribuição. A meta da auditoria
permanece ativa.
