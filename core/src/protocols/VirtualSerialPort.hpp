#pragma once

#include <string>

namespace lasecsimul::protocols {

/** Portas seriais virtuais sem driver (Linux/macOS), com o mesmo contrato do com0com no Windows: uma
 * porta "COM3" e' um par de pontas ligadas uma na outra; o outro programa abre a ponta COM3 e a
 * simulacao abre a ponta LSIM_COM3. Aqui as pontas sao pseudoterminais, e os nomes sao links em
 * `virtualSerialPortDirectory()`. Nao precisa de administrador.
 *
 * Um processo proprio (`lasecsimul-core --virtual-serial-port COM3`) mantem o par vivo, de modo que a
 * porta existe e o outro programa continua conectado mesmo com a simulacao parada. Quem cria, lista e
 * remove e' extension/src/serialport/virtualPorts.ts; remover = apagar o link COM3. */

/** Pasta dos links: $LASECSIMUL_VIRTUAL_PORT_DIR, $XDG_RUNTIME_DIR/lasecsimul ou /tmp/lasecsimul-<uid>. */
std::string virtualSerialPortDirectory();

/** Cria a porta `name` e transfere bytes entre as pontas ate' o link ser apagado ou o processo receber
 * SIGTERM/SIGINT/SIGHUP. Devolve o codigo de saida do processo; o erro vai para stderr. */
int runVirtualSerialPort(const std::string& name);

} // namespace lasecsimul::protocols
