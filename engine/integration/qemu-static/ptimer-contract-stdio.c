/* Only the standalone contract executable: route library diagnostics to stdio.
 * SPDX-License-Identifier: GPL-3.0-or-later */
#include <stdio.h>
FILE *lqemu_stderr(void);
FILE *lqemu_stderr(void) { return stderr; }
