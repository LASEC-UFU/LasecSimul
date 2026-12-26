# Prefixo concluído antes de MMIO — R10 experimental

A capacidade opcional de checkpoint ganhou uma tabela v2 com
`commit_prefix`, acessível pelo owner real `CheckedCpuSession`. Ela pode
reter instruções concluídas antes de um MMIO bloqueado, evitando que esse
prefixo precise ser executado novamente depois de um aborto. A operação
não executa o acesso MMIO e não aceita tempo futuro no Scheduler.

A API v1 continua disponível, com o layout de 40 bytes, estado de 144
bytes, resolução estrita e o mesmo símbolo/ordinal de consulta. A tabela
v2 acrescenta uma função, sem nova exportação. Um checkpoint aberto pela
v1 não pode ser convertido pela operação nova: recebe `ENOTSUP` e conserva
o escopo para resolução normal. A ausência de v2 também preserva saídas.

## Certificação conservadora

Quando existe MMIO bloqueado, o primeiro perfil aceita somente acesso
único Thumb de 16 bits, com instrução em backing executável não gravável
e sem alias gravável sobre seus dois bytes. A procedência deve ser uma
instrução interrompida, e SP, estado de sistema e controlador devem
permanecer iguais à captura. Os outros preflights de memória, relógio e
ptimer continuam obrigatórios. Casos não certificados recebem `EAGAIN`,
mantendo checkpoint, RAM e saída para aborto e replay normais.

O comparador permite mudanças nos registradores gerais e flags, além do
campo interno de síndrome preenchido por `cpu_loop_exit_restore`. Esse
campo é diagnóstico de restauração da tradução; não houve despacho de
uma exceção guest na barreira certificada. Demais campos continuam na
comparação. Uma entrada ou saída real de exceção não é liberada por essa
exceção do comparador.

Não basta olhar o PC: uma instrução STM pode gravar RAM e só depois parar
no MMIO seguinte, sem concluir a instrução. Reter esse trecho publicaria
um efeito parcial. O teste misto reproduz isso, exige recusa e comprova
que o aborto recupera a RAM inteira. Código gravável, alias gravável,
PUSH com alteração de SP, CPSID, instrução larga e múltiplos acessos têm
fallback explícito. Comparações completas podem recusar outros prefixos
válidos; isso reduz a aplicabilidade, sem autorizar um caso desconhecido.

## Evidência

A campanha final `campaign-v3` passou em 194 processos:

- 54 regressões anteriores, incluindo API v1, timer, rollback e rejeições;
- 120 comparações de dez programas, três frequências (12, 16 e 168 MHz),
  dois compiladores (GCC/MSVC) e duas execuções (referência/candidata);
- 14 guardas: transição de IRQ até MMIO no handler, DLL histórica sem v2
  e cinco tabelas v2 malformadas nos dois compiladores;
- seis controles negativos, removendo individualmente a proteção de
  múltiplos acessos, alias de código e estado de sistema.

As comparações exigem igualdade de 128 KiB de RAM, 16 registradores mais
xPSR (índice GDB 25), ciclos, tempo racional/fase e trace MMIO com endereço,
valor, tamanho e ciclo. Os casos elegíveis preservam o prefixo; os demais
abortam e repetem. O pedido concorrente de saída sobrevive ao commit.
O encerramento normal drena RCU e termina a thread, sem quarentena.

Foram recompiladas quatro unidades nativas na base e reutilizados 718
objetos da composição verificada. Variantes recompilam somente a unidade
afetada. A DLL mantém 205 exports/ordinais e os imports anteriores. O main
oficial também foi recompilado; a regressão do editor verifica 32 épocas
em 18 processos, comparando os históricos digitais/analógicos com o aceite
anterior. O pacote textual e seus hashes estão em
[execucao/r10-checkpoint-prefix/manifesto.json](execucao/r10-checkpoint-prefix/manifesto.json).

As primeiras campanhas de desenvolvimento não são aceites: v1/v2 pararam
por ajustes do runner, do cliente e da comparação da síndrome interna;
a v3 recompôs a base final e executou toda a matriz. Um ensaio de stack
apontando para MMIO terminou em
lockup guest e não comprova certificação de acesso durante empilhamento.
O teste aceito de exceção usa stack RAM válida e MMIO no handler. Não há
certificação geral de empilhamento MMIO nem de toda a ISA.

O pacote contém 253 entradas textuais e seu SHA-256 é
`7c89a12c2f8b0fba18bc3b3167ca8d3eac0ddf7521e026b796454b336e675e66`.

## Gates que permanecem abertos

O chamador ainda precisa reservar todos os escritores e observadores de
RAM, registradores e tempo. A proteção synchronized do Scheduler é apenas
parte dessa reserva; aliases brutos e outros produtores precisam aderir.
O caminho de produção não passa a usar a capacidade nem aumenta grants.
Faltam reserva do domínio contínuo, aceitação atômica no Core e integração
dos lotes maiores no driver. Não houve medição de throughput ou correção
demonstrada de IRQ100k nesta campanha.

Continuam abertos velocidades globais (1,00x a 3,00x e livre), FPGA/CLP,
áudio e gráficos em tempo simulado correto, RSS/soak, sete plataformas e
fidelidade, ciclo de vida global e SDK/fontes/notices/CI/distribuição.
A meta integral da auditoria permanece ativa. O pacote publica fontes
próprias, metadados e logs funcionais; não publica DLLs, corpos do SDK,
stdout de compiladores ou telemetria privada do PC.
