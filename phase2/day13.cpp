#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

int main(int argc, char** argv) {
    if (argc != 3) { std::fprintf(stderr, "用法: %s 源 目标\n", argv[0]); return 1; }

    int in = open(argv[1], O_RDONLY);
    if (in < 0) { perror("open 源文件"); return 1; }

    int out = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) { perror("open 目标文件"); close(in); return 1; }

    char buf[4096];
    for (;;) {
        long n = (long)read(in, buf, sizeof(buf));
        if (n == 0) break;                        // 读完了
        if (n < 0) { perror("read"); break; }

        // TODO：把 buf 里的 n 个字节，用循环写进 out（write 可能写不全）
        // 提示：done 从 0 开始，while (done < n) { ... }
        //       写失败用 perror("write") 并跳出

        int done =0;
        while(done<n){
            long m=(long)write(out,buf+done,n-done);
            if(m<0){
                perror("write");
                break;
            }
            done+=m;
        }
    }

    close(in);
    close(out);
    return 0;
}