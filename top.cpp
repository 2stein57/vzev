/*
 * Copyright (c) 2026 Thomas Meyer <thomas@familiemeyer.ch>
 * SPDX-License-Identifier: MIT
 */
#include "vzevdata_collection.h"


int main()
{
	vzev::vzevdata_collection d;

	d.load_folder("data");

	auto *z1 = d.get_data("CH11111111111111111111111111111111");
	printf("z1 %p\n",z1);
	z1->print_info();

	uint64_t tbase = vzev::convert_fromtime(2026,6,1);
	uint16_t *data = z1->get_usedata(tbase,vzev::convert_fromtime(2026,6,2));
	printf("data %p\n",data);
	if(data) {

		for(int i=0;i<24*4;i++) {
			printf("data[%d] %d (%s)\n",i,data[i],vzev::convert_toisotime(tbase + i*15*60).c_str());
		}
	}


	return 0;
}