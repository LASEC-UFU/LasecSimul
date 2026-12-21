/* Real C++ caller linked to the C metadata reader, as in the Core.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include "lqemu/chip_cpu.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>
int main(int argc,char **argv)
{
    if(argc!=2) return 2;
    std::ifstream file(argv[1],std::ios::binary|std::ios::ate);
    if(!file) return 2;
    auto length=file.tellg();if(length<=0) return 2;file.seekg(0);
    std::vector<unsigned char> image(static_cast<size_t>(length));
    bool read=static_cast<bool>(file.read(reinterpret_cast<char *>(image.data()),static_cast<std::streamsize>(image.size())));
    LqChipCpuConfig config{};
    if(!read || !lq_chip_cpu_config(image.data(),image.size(),&config)) return 1;
    if(std::strcmp(config.model,"cortex-m4f") || config.format!=3 || config.priority_bits!=4) return 1;
    std::puts("chip CPU C++: C linkage and v3 metadata passed");return 0;
}
