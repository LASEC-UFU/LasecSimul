# Regressão de armazenamento gerenciado LX6/LX7

O cliente independente de circuitos Xtensa foi ligado aos objetos imutáveis
do Main `04e04f9ac`, habilitando armazenamento gerenciado no carregador e
verificando a retirada dos leases desse armazenamento. Passaram 24 processos:
LX6/LX7, fatores Livre, 1,00x, 1,50x, 2,00x, 2,50x e 3,00x, com origens
0 e 123.456.789 ns. A DLL, os ELF e os descritores históricos foram preservados
por hash. Escritas, leitura, eco, tensão dos pinos, despertar por CCOMPARE e
retirada dos leases coincidiram com a referência em todos os casos.

O [manifesto e pacote textual](execucao/r10-owned-xtensa/manifesto.json)
conservam recibos, fonte do cliente transformado, script e logs atuais/de
referência. Nenhum binário, corpo de SDK ou diagnóstico do PC foi publicado.
A primeira execução parou antes dos ensaios porque o índice não incluía o
campo dedicado `providerSha256` do recibo histórico. A segunda verificou esse
vínculo e reutilizou o cliente já compilado após conferir seu recibo completo.
As duas tentativas permanecem locais, sem sobrescrita.

Isso verifica cargas independentes, não memória compartilhada entre núcleos.
Os clientes de dois núcleos usam explicitamente a mesma alocação; a classe
gerenciada ainda recusa vinculação simultânea a dois runtimes. Essa extensão
requer contrato próprio e permanece aberta, junto com a regressão gerenciada
SAM3X. Não houve reconstrução do provedor, benchmark, aumento de grants,
aceitação futura ou certificação ESP-IDF/placa completa. NativeCpu, solver,
lotes, tempo real, fatores sustentados, hardware/fidelidade, soak, UI real e
fontes/SDK/licenças/CI/distribuição continuam na meta integral ativa.
