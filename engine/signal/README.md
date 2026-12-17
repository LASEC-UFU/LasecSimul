# signal/

O LQEMU Signal Engine (etapa 7): como o que um periférico faz chega ao circuito e aos instrumentos.

Um sinal é publicado na forma mais compacta que satisfaz quem o observa: estado, transição, byte, quadro, transação, buffer, bloco,
forma de onda, função do tempo ou plano de transferência. Ligar um osciloscópio ou um analisador lógico muda só a forma de entregar,
nunca o que o firmware vê nem quando. Generaliza o que o LasecSimul já faz: SPI em bytes quando ninguém olha as bordas
(documentos 81–83), lotes de UART e I2C, a descrição da onda do PWM (documento 79), o DMA planejado (documento 82).
