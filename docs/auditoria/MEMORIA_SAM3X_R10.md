# Regressão gerenciada SAM3X PMC/PIO

A carga gerenciada passou 48 processos e 96 épocas do circuito SAM3X
PMC/PIO, ligados aos objetos imutáveis do Main `04e04f9ac`. Foram seis
fatores (Livre e 1,00x–3,00x), duas origens, caminhos exclusivo/serviço e
planejamento idle desligado/ligado. As épocas do serviço reutilizam o backend
persistente; não representam reabertura do backend exclusivo terminal.

O cliente habilita `managedMemory`, observa as palavras de RAM pela cópia
guardada na thread dona e descarta a referência do observador antes de
verificar a retirada dos leases. Todas as linhas `SAM TRACE` e conclusões
coincidiram com a referência, incluindo PIO, IRQ12 elétrica e mudanças de
relógio para 12, 6 e 84 MHz. Os checks de RAM, níveis elétricos, saúde do MCU
e recursos retirados passaram. Não houve injeção adicional de RAM.

O [manifesto e pacote textual](execucao/r10-owned-sam3x/manifesto.json)
preservam o script, cliente transformado, recibos e os 48 pares de logs.
Hashes de todos os insumos e do grafo de objetos foram conferidos antes/depois;
o arquivo publicado foi relido e verificado por entrada. Binários e corpos de
SDK não integram o pacote, nem configurações ou telemetria do computador.

O provedor ARM usado é o histórico dessa campanha SAM3X, SHA-256
`e1c2c17c2ea091f483b3ca191d131f3971bdbb3f06f743360c8913e637ec3848`.
Não foi reconstruído ou substituído pelo ARM v9. O novo Core é MSVC. Estes
resultados não aprovam automaticamente outros provedores, o Core GCC,
Arduino/USB/ADC/UART completos ou fidelidade física da Due.

A regressão gerenciada do recorte PMC/PIO deixa de estar pendente. Permanecem
abertos o compartilhamento gerenciado entre runtimes, cobertura temporal de
NativeCpu/solver e demais produtores, aceitação futura e lotes reais, tempo
real/IRQ100k, fatores sustentados, placas e hardware completos, soak/RSS,
interface real e fontes/SDK/licenças/CI/distribuição. Não houve benchmark ou
aumento de grants nesta etapa. A meta integral da auditoria continua ativa.
