# Memória gerenciada compartilhada entre núcleos Xtensa — R10

## Resultado

`CheckedMemoryStorage` agora aceita bindings de mais de um runtime quando todos
pertencem ao mesmo domínio de acesso aceito e à mesma thread de owner. Um
binding de outro Scheduler/domínio ou thread continua recusado. Cada runtime
registra seu próprio produtor de invalidação; leituras e views nativas exigem
que todos os produtores associados continuem válidos. A liberação remove só o
binding que encerrou, preservando os demais.

A campanha no Core atual executou **48 processos funcionais** nos perfis ESP32
LX6 e ESP32-S3 LX7: seis fatores (1x, 1,5x, 2x, 2,5x, 3x e Livre), duas origens
de tempo e idle ligado/desligado. Cada trace GPIO coincidiu com seu baseline.
Dois runtimes compartilharam o mesmo `CheckedMemoryStorage`; depois que o
primeiro parou, o segundo continuou dirigindo os GPIOs e a lease permaneceu
viva. Ao encerrar o segundo, a lease expirou. O ciclo foi repetido por três
épocas em cada processo.

Isto fecha uma lacuna funcional de compartilhamento/retirada de RAM para esta
rota de GPIO dual-core. Não mede throughput nem prova performance melhor. Também
não fecha restart/unload nativo, rollback parcial, todos os produtores de
memória, concorrência entre Schedulers ou fidelidade completa do ESP32/S3.
O critério de compatibilidade é deliberadamente restrito: mesmo Scheduler,
domínio e thread de owner.

## Risco e contrato

O agregado de invalidação visita todos os produtores ligados à storage antes de
expor a memória. A inicialização reserva a capacidade do vetor antes de alterar
bindings; falha na nova invalidação não deve deixar uma associação parcial. Uma
retirada não libera bytes enquanto outro runtime continua associado. Não se
permite acesso privado/foreign durante reserva, nem se trata `shared_ptr` como
prova de sincronização.

O teste de integração cobre dois cores e retirada ordenada dentro de um único
Scheduler. Não contém um segundo Scheduler/thread como controle negativo; a
recusa dessa composição decorre da validação de domínio/thread e requer teste
próprio antes de ampliar o contrato para donos distribuídos.

## Evidência

O [manifesto](execucao/r10-shared-owned-xtensa-v1/manifesto.json) e o pacote
[textual](execucao/r10-shared-owned-xtensa-v1/evidencias.zip) preservam os 48
logs, traces, fontes do fixture, recibos do Core/provedor e hashes. A campanha
foi ligada ao Main reconstruído em cache isolado com um compilador; não houve
rebuild do provedor nativo nem campanha de velocidade.

## Reprodução

O Main deve ser reconstruído com os fontes atuais e os clientes ligados ao
grafo/flags desse Main. Para cada combinação do relatório de referência, o
fixture deve confirmar a igualdade de linhas `GPIO TRACE` com o log baseline,
além das assertions de lease e retirada:

```powershell
python -B engine/integration/qemu-static/test_current_shared_owned_xtensa.py `
  --core <main-atual/report.json> `
  --reference <campanha-gpio-dual-core/report.json> `
  --output <diretorio-novo>

python -B engine/integration/qemu-static/publish_shared_owned_xtensa.py `
  --core <main-atual/report.json> `
  --reference <campanha-gpio-dual-core/report.json> `
  --experiment <diretorio-da-campanha> `
  --output <publicacao-nova>
```

O artefato não é distribuição autossuficiente: depende do SDK/provedor já
identificado pelos recibos e não carrega binários.
