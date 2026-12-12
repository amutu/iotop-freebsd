/* SPDX-License-Identifier: GPL-2.0-or-later

Copyright (C) 2014  Vyacheslav Trushkin
Copyright (C) 2020-2026  Boian Bonev

This program is free software; you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation; either version 2 of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License along with this program; if not, write to the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301, USA.

*/

#include "iotop.h"

#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/types.h>

#ifdef __linux__

#include <syscall.h>
#include <linux/capability.h>

inline int system_checks(void) {
	int vm_event_counters=0;
	int root_or_netadm=0;
	int io_accounting=0;
	uint64_t i,o;

	if (!is_a_process(getpid())) {
		printf("Looks like /proc is not mounted.\n");
		return 1;
	}

	if (geteuid()==0)
		root_or_netadm=1;
	else {
		struct __user_cap_header_struct caphdr={.version=_LINUX_CAPABILITY_VERSION_3,.pid=0,};
		struct __user_cap_data_struct cap[_LINUX_CAPABILITY_U32S_3];

		if (!syscall(SYS_capget,&caphdr,cap))
			if (cap[CAP_TO_INDEX(CAP_NET_ADMIN)].effective&CAP_TO_MASK(CAP_NET_ADMIN))
				root_or_netadm=1;
	}
	if (!root_or_netadm) {
		printf(
			"The Linux kernel interfaces that iotop relies on now require root privileges\n"
			"or the NET_ADMIN capability. This change occurred because a security issue\n"
			"(CVE-2011-2494) was found that allows leakage of sensitive data across user\n"
			"boundaries. If you require the ability to run iotop as a non-root user, please\n"
			"configure sudo to allow you to run iotop as root.\n"
			"\n"
			"Alternatively to using sudo the NET_ADMIN capability can be set by\n"
			"\n"
			"\t$ sudo setcap 'cap_net_admin+eip' <path-to>/iotop\n"
			"\n"
			"Be warned that this will also allow other users to run it and get access to\n"
			"information that normally should not be available to them.\n"
			"\n"
			"Please do not file bugs on iotop about this.\n");

		return EACCES;
	}

	io_accounting=is_a_file("/proc/self/io");
	vm_event_counters=!get_vm_counters(&i,&o);
	if (!io_accounting||!vm_event_counters) {
		printf("Could not run iotop as some of the requirements are not met:\n");
		printf("- Linux >= 2.6.20 with\n");
		if (!io_accounting)
			printf("  - I/O accounting support (CONFIG_TASKSTATS, CONFIG_TASK_DELAY_ACCT, CONFIG_TASK_IO_ACCOUNTING)\n");
		if (!vm_event_counters)
			printf("  - VM event counters (CONFIG_VM_EVENT_COUNTERS)\n");
		return 1;
	}
	return 0;
}

#else /* __FreeBSD__ */

#include <stdlib.h>

inline int system_checks(void) {
	if (geteuid()!=0) {
		printf(
			"iotop on FreeBSD reads the byte counters of the tasks through dtrace,\n"
			"which needs root privileges. Run it as root or through sudo.\n"
			"\n"
			"If you only need the list of the tasks and their command lines, they are\n"
			"readable by any user, but the byte counters are not.\n");
		return EACCES;
	}

	if (access("/usr/sbin/dtrace",X_OK)) {
		printf("Could not run iotop: dtrace is not installed (it is part of the base system in FreeBSD).\n");
		return 1;
	}
	if (access("/dev/dtrace/dtrace",R_OK)) {
		// the device node is created by the dtrace module itself when it loads,
		// so loading the modules is all that is needed; dtraceall pulls in dtrace
		// and its dependencies. kldload needs root, which is required here
		// anyway. The modules do not survive a reboot, so this runs on the first
		// use after every boot.
		(void)system("/sbin/kldload dtraceall >/dev/null 2>&1");
		if (access("/dev/dtrace/dtrace",R_OK)) {
			printf(
				"Could not run iotop: /dev/dtrace/dtrace is not readable and the dtrace\n"
				"kernel modules could not be loaded automatically. Load them with:\n"
				"\tkldload dtraceall\n"
				"or check that the kernel supports dtrace.\n");
			return 1;
		}
	}
	return 0;
}

#endif // __linux__
