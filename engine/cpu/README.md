# cpu/

A interface de CPU do LQEMU (`include/lqemu/cpu.h`) e os mecanismos que a implementam. O MCU Engine só fala com a CPU por ela;
trocar o mecanismo de execução não muda periférico nenhum.

| Mecanismo | Arquiteturas | Situação |
|---|---|---|
| `tcg/` | ARM primeiro; Xtensa e RISC-V planejados | contadores/paradas, saída, IRQ/WFI, mapas/permissões, depuração e callbacks MMIO testados com CPU real; backend completo da API ainda pendente |
| `avr/` | AVR | interpretador ou TCG, conforme o protótipo P4 |

Regra da interface: nenhuma chamada por instrução. A CPU executa até gastar um orçamento de ciclos, dormir, ou encontrar algo que
só o MCU Engine resolve (um acesso de MMIO que precisa de evento, uma interrupção nova).

A primitiva e seus pré-requisitos estão em [tcg/README.md](tcg/README.md).
Ela ainda não registra um mecanismo `tcg-arm` na tabela pública. Os testes
atuais de conformidade da API pública continuam usando a CPU sintética.
