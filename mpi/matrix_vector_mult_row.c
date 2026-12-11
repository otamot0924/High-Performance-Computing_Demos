#include <mpi.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>

#define M 2000
#define N 2000
#define SHOULD_PRINT_RESULT false

double a[M][N]; // matrix
double b[N]; // vector
double c[M] = {0.0}; // result

int main(int argc, char *argv[]) {

    int id; // id of CPU
    int p; // number of processes

    double time;

    MPI_Init(&argc, &argv);
    MPI_Comm_rank(MPI_COMM_WORLD, &id);
    MPI_Comm_size(MPI_COMM_WORLD, &p);

    // init matrix
    for (int i = 0; i < M; i++) {
        for (int j = 0; j < N; j++) {
            a[i][j] = 1.1;
        }
    }

    // init vector
    for (int j = 0; j < N; j++) {
        b[j] = 1.1;
    }

    // rowwise decomposition
    int *global_rows_count = (int *)malloc(p * sizeof(int)); // rows this process owns
    int *disp = (int *)malloc(p * sizeof(int)); // displacement

    int base_rows = M / p;
    int remainder = M % p;
    int offset = 0;

    for (int i = 0; i < p; i++) {
        
        int extra_rows = i < remainder ? 1 : 0; // former remainder processes get extra rows
        global_rows_count[i] = base_rows + extra_rows;
        disp[i] = offset;
        offset += global_rows_count[i];

    }

    // getting own data
    int local_rows_count = global_rows_count[id];
    int start_row = disp[id];
    int end_row = start_row + local_rows_count;

    // local result
    double *local_c = (double *)calloc(local_rows_count, sizeof(double));
    
    MPI_Barrier(MPI_COMM_WORLD); // stop to sync all
    time = -MPI_Wtime(); // start the timer

    for (int i = start_row; i < end_row; i++) {
        local_c[i - start_row] = 0.0;
        for (int j = 0; j < N; j++) {
            local_c[i - start_row] += a[i][j] * b[j];
        }
    }

    // gather all local c
    MPI_Allgatherv(local_c, local_rows_count, MPI_DOUBLE, c, global_rows_count, disp, MPI_DOUBLE, MPI_COMM_WORLD);

    time += MPI_Wtime(); // stop the timer

    if (id == 0) {
        printf("%d processes, M = %d, N = %d, time used: %f s\n", p, M, N, time);
        
        if (SHOULD_PRINT_RESULT) {
            printf("result vector c: ");
            for (int i = 0; i < M; i++) {
                printf("%.2f ", c[i]);
            }
            printf("\n");
        }
    }

    free(global_rows_count);
    free(disp);
    free(local_c);

    MPI_Finalize();

    return 0;

}