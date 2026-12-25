# Falhas no bootstrap de dois cores M4

Continuação do [fechamento de uma instância](FALHA_BOOTSTRAP_SERVICO_R01.md).
O serviço agora retira as formas testadas de falha no primeiro ou segundo
slot de um plano de dois M4. Isso não encerra R01 nem a auditoria integral.

## Propriedade e sequência

O serviço distingue o número de slots pedidos das CPUs efetivamente
criadas. Boot, fechamento do owner e confirmação terminal usam uma máscara
estável das CPUs existentes. Uma falha inicial pode deixar nenhuma CPU;
uma falha no segundo slot pode deixar somente o primeiro core; uma falha
tardia pode deixar os dois, um deles sem sucesso de qdev. Slots que nunca
chegaram a criar CPU não são conduzidos como se possuíssem uma fibra.

O bitmap de instâncias falhas escolhe o fechamento apropriado de cada
core. O peer realizado usa seu protocolo normal; o core falho usa o
protocolo validado de realização parcial. O owner encerra todas as CPUs
existentes antes da retirada de CPU/grafo e do shutdown compartilhado.
O tratamento já existente de thread/condição RR compartilhadas continua
aplicável antes de liberar o armazenamento de cada CPU.

`lq_tcg_arm_service_failed_build` restringe o rollback inicial ao core que
o próprio serviço está construindo, em I/O/BQL, na thread registrada,
antes de ready/closing. As outras CPUs registradas precisam ser os peers
M4 já realizados desse serviço, sem execução. Não se admite retirar um
peer como se fosse o alvo falho. As guardas de forma, referências, mapas,
VMState, AS/vCPU e RCU do core continuam sendo verificadas.

Isso permite retirar uma CPU ainda não publicada ou parcialmente
registrada enquanto o primeiro core permanece pertencendo ao serviço.
Retirar o grafo inicial falho não libera a reserva interna de runtime se
o peer ainda existe. O bootstrap continua recusado para o consumidor:
nenhuma sessão é aberta em um grupo que falhou.

## Falha encontrada durante a implementação

A primeira matriz parou no ponto 11 do segundo slot: erro `-EPERM`,
primeiro core em OWNER_CLOSED e segundo ainda em FAILED. A sonda ampliada
registrou a fase e o status sem forçar cleanup.

A consulta da CPU cujo handler havia terminado, mas cujo qdev ainda não
marcara sucesso, aceitava o caso com peers somente enquanto o serviço
estava em construção. O fechamento já estava na fase de owner. A consulta
agora também aceita a guarda existente de owner do serviço: CPU conhecida,
thread dona, máscara de boot concluída e peers conhecidos sem execução.
As verificações completas dos recursos da CPU continuam obrigatórias.
O caso isolado passou depois da correção; esse resultado diagnóstico não
foi usado como substituto da matriz completa repetida.

## Validação nativa

Passaram 158 fechamentos, com os onze pontos de injeção documentados na
campanha anterior e relógios legacy/rational:

- 50 casos repetem o perfil de um core;
- 88 cobrem os dois slots de um plano de dois cores, com chamador
  inicialmente thread ou fibra;
- 12 mantêm referência ao grafo falho nos pontos 6/9/11 dos dois slots;
- oito mantêm referência ao peer válido quando o segundo slot falha nos
  pontos 1/4/6/11.

São 108 fechamentos do plano de dois cores. As referências retidas precisam
impedir a liberação final até serem devolvidas. O teste confere CPUs
existentes antes do close, handles nulos ao final, ausência de CPUs/serviço,
estado de fibra restaurado, bind recusado e recusa de novo runtime depois
do encerramento terminal. As guardas de construção são exercitadas com
core incorreto, fase/ready/closing/thread incorretas, peer como alvo e
`current_cpu` incompatível, com restauração imediata dos controles privados.
Os checks usam condições explícitas, independentes de assertions opcionais.

Oito observações separadas confirmaram a recusa anterior nos planos de
um e dois cores. Sua referência é a composição de 722 unidades, SHA256
`0982d8b7878fa7846db4bddf9accb8b3f547c20daba804f957ba15c4e0067580`.
As DLLs de sonda contêm hooks privados; a DLL de produto é ligada
separadamente sem esses hooks. Compilaram-se duas unidades, `arm_runtime.c`
e `arm_core.c`, reutilizando 720 objetos protegidos. Entre os 2.099 fontes
materializados, mudaram `arm_core.c`, `arm_service.inc` e `arm_service.h`.
Essa composição incremental não é reconstrução nativa limpa.

A candidata de produto tem SHA256
`6a62e74826a91982ee28427a20e1181d2f0ac53e720be6ca20aec93bf6217aeb`.
A DLL sem hooks passou em 16 processos nativos do Core com GCC/MSVC:
12 processos de serviço de dois cores, com 780 sessões lógicas, e quatro
processos de clock/idle de um core, com 12 sessões. Os 34 fixtures e oito
controles históricos de recuperação do host também passaram. Os clientes
reais foram recompilados; não é build completo do aplicativo Core.

Coincidiram os 203 nomes/ordinais de exports, os 22 imports e os metadados
VERSIONINFO/tipos de recurso Windows da referência e da DLL de produto.
As novas funções internas não ampliam a tabela pública da ABI.

Evidências: [manifesto nativo](execucao/r01-native-service-dual-failure/manifesto.json),
[arquivo de texto](execucao/r01-native-service-dual-failure/evidencia-texto.zip)
e [manifesto Core](execucao/r01-service-dual-failure-core/manifesto.json).
A primeira matriz recusada, o diagnóstico de fases e o caso isolado
posteriormente aprovado têm logs e épocas de fontes próprios conservados
como histórico. Não contam como casos da matriz final. Os arquivos
publicados contêm texto e fontes próprios, sem corpos nativos/SDK,
binários ou logs privados do computador.

## Limites

A matriz aprova essas formas de falha com M4 e o perfil de descritor
ensaiado. Falhas arbitrárias, outros modelos/perfis e M3/Xtensa ainda
precisam de provas próprias. Fechamento terminal não recria registries,
roots ou um runtime no mesmo processo; restart/unload permanecem abertos.
Não há novo benchmark, ganho de velocidade/RSS, soak de firmware ativo ou
aceite de distribuição/CI/fontes/notices. As demais plataformas, IRQ100k,
causalidade de 1,71x e fatores globais continuam na meta integral.
