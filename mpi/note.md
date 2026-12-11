# High Performance Computing - MPI

## MPI是啥？

將一個程式分散給不同CPU來做平行化運算，MPI負責讓不同CPU之間可以溝通。

## 基本概念

* process = CPU，像是學生
* rank =  CPU的號碼，像是座號
* size = 參與通訊的CPU數量，像是全班的人數
* MPI_COMM_WORLD = 通訊群組，像是全班的LINE群組
* 變數 = 分散式記憶體，像是每個學生自己的筆記本，不共用
* 程式 = Single Program, Multiple Data (SPMD)，像是每個同學拿到一樣的考卷說明，根據座號寫不同的題目


## Functions

### 一般的

* MPI_Init(&argc, &argv) = 寫MPI前都要call一次，參數會在執行時傳入
* MPI_Comm_rank(comm, &rank) = 我是幾號
* MPI_Comm_size(comm, &size) = 全班多少人
* MPI_Barrier(comm) = 擋一下，用來同步所有CPU
* MPI_Wtime() = 可以用來計時
* MPI_Finalize() = 寫完MPI要結束一樣要call一次

### 點對點通訊

學生跟學生之間傳紙條，有人送有人收，只有收送的人有參與通訊。

* MPI_Send(  
    *message, 要送的訊息 (來源串列)
    count, 送多少個
    type, 資料是哪種
    dest, 送給誰
    tag, 編號 (用來區分現在在傳啥)
    comm 在哪個群組 
) = 送紙條

* MPI_Recv(  
    *message, 要收到哪 (結果串列)
    count, 收多少個
    type, 資料是哪種
    source, 誰送的
    tag, 編號 (用來區分現在在收啥)
    comm, 在哪個群組
    *status 紀錄狀態
) = 收紙條

問題：如果每個學生都先收再送，變成互相都在等對方，導致deadlock  
解決：先送再收

### 集體通訊

群組內每個學生都要參與。

* MPI_Reduce(  
    *operand, 第一個元素的位址 (來源串列)  
    *result, 第一個結果的位址 (結果串列)  
    count, 做幾次  
    type,   
    operator, 做什麼運算  
    root, 結果送給誰  
    comm 在哪個群組  
) = 每個學生自己算，算完給老師統計

* MPI_Bcast(  
    *buffer, 第一個元素的位址 (來源串列)  
    count, 要廣播幾個
    type, 資料是哪種
    root, 誰負責廣播
    comm 在哪個群組  
) = 老師廣播宣布考試範圍，每個學生聽到的一樣

* MPI_Gatherv(
    *send_buffer, 送 (來源串列)
    *send_cnt, 分別送多少
    send_type, 送的資料是哪種  
    *recv_buffer, 收 (結果串列)  
    recv_cnt, 收多少  
    *recv_disp, 收的資料分別在串列的哪 (指定位移量來指定順序)  
    recv_type, 收的資料是哪種
    root, 誰負責收  
    comm 在哪個群組
) = 分散考卷，指定每人幾份，每個學生手上可能有不同份

* MPI_Scatterv(
    *send_buffer, 送 (來源串列)
    *send_cnt, 分別送多少  
    *send_disp, 資料分別在串列的哪 (指定位移量來指定順序)  
    send_type, 送的資料是哪種
    *recv_buffer, 收 (結果串列)  
    recv_cnt, 收多少  
    recv_type, 收的資料是哪種
    root, 誰負責送  
    comm 在哪個群組
) = 分散考卷，指定每人幾份，每個學生手上可能有不同份

* MPI_Allgatherv(  
    *send_buffer, 送 (來源串列)
    send_cnt, 送多少
    send_type, 送的資料是哪種
    *recv_buff, 收 (結果串列)
    *recv_cnt, 分別收多少  
    *recv_disp, 收的資料分別放在串列的哪 (指定位移量來指定順序)  
    recv_type, 收的資料是哪種  
    comm 在哪個群組
) = 每個學生手上可能有不同數量的考卷，收回來統計，每個學生都拿到相同的全班成績單，相當於收集+廣播

* MPI_Alltoallv(  
    *send_buffer, 送 (來源串列)  
    *send_cnt, 分別送多少  
    *send_disp, 資料分別在串列的哪 (指定位移量來指定順序)  
    send_type, 送的資料是哪種
    *recv_buffer, 收 (結果串列)  
    recv_cnt, 收多少  
    *recv_disp, 收的資料分別在串列的哪 (指定位移量來指定順序)  
    recv_type, 收的資料是哪種  
    comm 在哪個群組
) = 全班互換講義

### 群組管理

* MPI_Dims_create(  
    nodes, 多少CPU
    dims, 多少維度
    *size 大小多大
) = 創維度

* MPI_Cart_create(  
    old_comm, 舊的群組
    dims, 多少維度
    *size, 大小多少
    *periodic, 要不要週期性 (繞一圈)
    *reorder, 要不要重排
    *cart_comm 新的群組  
) = 給新的群組，用指定維度

* MPI_Cart_coords(  
    comm, 群組
    rank, 座號
    dims, 維度
    *coords 放座標
) = 座號轉座標

* MPI_Cart_rank(  
    comm, 群組
    *corrds, 座標
    *rank 放座號
) = 座標轉座號

* MPI_Comm_split(  
    comm, 群組
    partition, 分到哪一班
    new_rank, 新座號
    *new_comm 新群組  
) = 全班再分班，會有新座號跟群組