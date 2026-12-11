#include <stdio.h>

#define M 4
#define N 4

int a[M][N]; // matrix
int b[N]; // vector
int c[M] = {0}; // result

int main() {

    for (int i = 0; i < M; i++) {
        for (int j = 0; j < N; j++) {
            c[i] += a[i][j] * b[j];
        }
    }

    return 0;

}