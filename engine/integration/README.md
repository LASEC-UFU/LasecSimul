# integration/

A ponte entre o LQEMU e o Core do LasecSimul (etapa 4). Quatro formas comparadas por medida (protótipo P5): processo separado
(como hoje), biblioteca com uma thread por MCU, biblioteca executada pela thread de simulação do Core, e biblioteca com um conjunto
de threads para vários MCUs. O processo separado continua disponível para isolar falhas e depurar.
