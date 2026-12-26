# Validação compartilhada na decodificação de snapshots

## Estado da integração

A alteração foi integrada aos fontes próprios, ao perfil fechado v9 e ao
runtime local versionado. A reconstrução completa das 722 unidades nativas,
sem reúso de objetos e com 2.178 dependências conferidas, passou. O Main,
quatro CTests e os onze estágios de aceite passaram, incluindo replay,
guardas, SAM3X, IRQ100k e editor. Preferências globais não foram alteradas.
Esta etapa não encerra R10 nem a meta completa da auditoria.

## Mudança selecionada

O decodificador agregado validava o envelope e o contexto, depois voltava a
executar essas verificações nas entradas públicas de CPU e controladores.
Agora ele fornece a visão já validada a dois leitores internos. Os leitores
públicos conservam suas verificações independentes de envelope, propriedade,
modelo e sobreposição. Todos os decodificadores de campos e as invariantes
agregadas de IRQ e tempo continuam executados.

A visão é imutável, limitada ao contexto vivo validado na thread proprietária
sob BQL e não escapa da chamada. Os resultados continuam possuindo cópias
dos dados; falhas preservam as saídas. Não mudam formato de snapshot, grants,
captura/restauração de RAM, orçamento, relógios ou interfaces públicas.
Os corpos dos três fontes C correspondem ao candidato medido, retirado
somente o include temporário usado para declarar as funções internas.

## Experimentos e evidência já obtida

O primeiro candidato substituiu as duas alocações temporárias da validação
de IRQ por estruturas locais zeradas, somando 26.944 bytes. Passaram 464
processos funcionais, 16 de ABI, dois controles de corrupção e 76.800
comparações sintéticas. Em 84 janelas, as razões medianas no caminho Core
ficaram em 0,9968, 1,0085 e 0,9823 para lotes 16/64/256. Essa alteração
permanece somente no experimento e não foi integrada ao produto.

O segundo candidato compartilha a validação inicial. Recompilou três
unidades por variante, reutilizando 719 objetos conferidos; preservou os
205 exports/ordinais, imports e recursos. Passaram 464 processos funcionais,
16 de ABI e dois controles de corrupção. Em 150 processos diagnósticos,
o plano agregado completo foi comparado byte a byte com o caminho anterior.
Uma campanha adicional passou 232 processos, oito de ABI e 20.700 verificações
de buffers alterados, truncados, nulos, excessivos e sobrepostos, incluindo
preservação das saídas nas recusas.

Foram alternadas 84 janelas sem compilação ou perfilamento concorrentes,
sete pares por modo/lote. Toda a RAM de 128 KiB, 17 registradores e os cinco
campos do relógio foram comparados. Outros 12 processos perfilaram os
wrappers somente depois do throughput.

| Modo | Lote | Razão mediana anterior/novo | Pares mais rápidos |
|---|---:|---:|---:|
| Prefixo | 16 | 1,0949 | 7/7 |
| Prefixo | 64 | 1,0959 | 7/7 |
| Prefixo | 256 | 1,0572 | 6/7 |
| Core vazio | 16 | 1,1014 | 5/7 |
| Core vazio | 64 | 1,0895 | 7/7 |
| Core vazio | 256 | 1,0523 | 6/7 |

Há dispersão, especialmente nos lotes de 16 e 256 do caminho Core.
O cliente de custo é um binário histórico congelado, conferido por hash;
seus fontes não representam o Main atual. Divergências de fontes históricas
ficam registradas sem alterar os recibos antigos. A carga é um laço sintético
sem MMIO/IRQ, com instantes já aceitos num Scheduler vazio. Esses números
não são fatores de velocidade de circuito, IRQ100k ou ciclos físicos.

A DLL completamente reconstruída repetiu outras 84 janelas, seguidas de
12 processos de perfil, contra a DLL v8 com o mesmo cliente histórico:

| Modo | Lote | Razão mediana anterior/reconstruído | Pares mais rápidos |
|---|---:|---:|---:|
| Prefixo | 16 | 1,0804 | 7/7 |
| Prefixo | 64 | 1,0730 | 6/7 |
| Prefixo | 256 | 1,0712 | 7/7 |
| Core vazio | 16 | 1,1095 | 7/7 |
| Core vazio | 64 | 1,0710 | 7/7 |
| Core vazio | 256 | 1,0670 | 7/7 |

As medianas do candidato no caminho Core foram 19,77, 21,37 e 23,30 µs/lote.
O ganho de aproximadamente 7–11% se mantém no artefato final. A dispersão
continua registrada, inclusive o par mais lento do prefixo de 64 unidades.

## Perfil e gates restantes

O perfil v9 contém quatro deltas sobre o perfil v8 e soma 40 payloads próprios,
mantendo a receita-base v8. SHA-256:
`8e74626661dec621b6bf207a1b52bd360d6d81b4a6e7483df6f3dc3be6ca64ab`.
O pacote relocável inventaria 1.741 arquivos e congela sete carregadores.
Passaram oito recusas do perfil novo, oito do anterior e 16 do pacote,
sem invocar compilador.

O verificador da reconstrução confirmou os 40 payloads, sete carregadores
congelados, mesmos 205 exports/ordinais, imports e recursos. SHA-256 da DLL:
`1bfd9b84568344ec81802af50acc596e63f0e36709c0719913593d77377f8172`.
O replay final passou 232 processos e oito de ABI GCC/MSVC. Passaram seis
guardas positivas, seis recusas de três DLLs quebradas e 48 processos SAM3X
com 96 épocas. Estes últimos não encerram snapshot/restart M3 ou placa Due.

A comparação IRQ100k usou o mesmo grafo atual do Core e 56 janelas pareadas.
As razões medianas v9/v8 ficaram em 1,0039 no exclusivo e 1,0054 no serviço,
com dispersão; não demonstram ganho relevante nessa carga. As medianas por
metade do candidato ficaram em 0,3093/0,3087x e 0,3175/0,3181x, respectivamente.
Os 20.006 acessos MMIO e a RAM completa permaneceram iguais. IRQ100k continua
abaixo de tempo real.

O bundle final fica em
`build/lqemu-dev/f411-main-v9-1bfd9b845683-3170c07b`, com Main e DLL cujos bytes
foram verificados. As duas disposições passaram sete positivos, um negativo
e 28 épocas de editor cada, com históricos iguais em Livre, 1,00x–3,00x e
troca. Main/IPC são reais; a superfície VS Code é simulada. O runtime dispensa
SDK no PATH deste ambiente e preserva os requisitos de runtime do Windows.
Não altera a preferência de provedor do usuário nem publica binários.

O pacote textual em
[`execucao/r10-shared-view/manifesto.json`](execucao/r10-shared-view/manifesto.json)
conserva o experimento não promovido, o candidato selecionado, a reconstrução
e o runtime. O leitor usa apenas a biblioteca padrão e dados arquivados:
reconfere 1.392 replays, 48 processos de ABI, 252 janelas de throughput,
36 perfis, comparações sintéticas, RAM e MMIO. Dois controles com hashes
renovados alteram um registrador e uma razão; ambos são recusados. Não inclui
corpos de SDK, binários ou telemetria do PC. O coletor do PC permaneceu ativo.

Continuam abertos cobertura dos produtores reais, aceitação temporal e lotes
maiores no produto, IRQ100k/tempo real, fatores sustentados/Livre, hardware e
fidelidade das sete plataformas, soak/RSS, UI real e fontes/SDK/notices/CI/
distribuição. A meta permanece ativa.
