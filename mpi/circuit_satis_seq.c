#include <time.h>
#include <stdio.h>
#define EXTRACT_BIT(n, i) ( ( n & ( 1 << i ) ) ? 1 : 0 )

void ShowExeTime(clock_t start, clock_t end) {
    double exeTime = (double)(end - start) / CLOCKS_PER_SEC;
    printf("%6.3f s\n", exeTime);
}

int main(int argc, char *argv[])
{
	int i;
	int id;
	int p;
	int global_solutions;
	int solutions;
	double time;
	double percent;
	int check_circuit(int, int);

	clock_t start = clock();

	for (int j = 0; j < 1000; j++) {
		for (i = 0; i < 65535; i++)
		{
			solutions += check_circuit(id, i);
		}
	}

	clock_t end = clock();

	ShowExeTime(start, end);

}

int check_circuit(int id, int z)
{
	int v[16];
	int i;
	
	for (i = 0; i < 16; i ++)
		v[i] = EXTRACT_BIT(z, i);
	
	if 
	( 
	(v[0] || v[1]) && ( !v[1] || !v[3] ) && ( v[2] || v[3] ) &&
	(!v[3] || !v[4]) && (v[4] || !v[5]) &&
	(v[5] || !v[6] ) && (v[5] || v[6]) &&
	(v[6] || !v[15]) && (v[7] || !v[8]) &&
	(!v[7] || !v[13]) && (v[8] || v[9]) &&
	(v[8] || !v[9]) && (!v[9] || !v[10]) &&
	(v[9] || v[11]) && (v[10] || v[11]) &&
	(v[12] || v[13]) && (v[13] || !v[14]) &&
	(v[14] || v[15])
	)
	{
		// printf("%d) %d%d%d%d%d%d%d%d%d%d%d%d%d%d%d%d\n", id,
		// v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8],
		// v[9], v[10], v[11], v[12], v[13], v[14], v[15]
		// );
		fflush(stdout);
		return 1;
	}
	fflush(stdout);
	return 0;
}
