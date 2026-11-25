#include <iostream>
#include <deque>
#include <mutex>
#include <condition_variable>
#include <thread>
using namespace std;

template <typename T>
class BoundedQueue{
public:
    BoundedQueue(size_t cap) : cap_(cap),stop_(false) {};
    
    bool push(const T& item){
        unique_lock<mutex> lock(mtx_);
        notfull.wait(lock,[this]{return buf_.size()<cap_ || stop_;});
        if(stop_) return false;

        buf_.push_back(item);
        lock.unlock();
        notempty_.notify_one();
        return true;
    }

    bool pop(const T& item){
        unique_lock<mutex> lock(mtx_);
        notempty_.wait(lock,[this]{return !buf_empty()||stop_;});
        if(buf_.empty()) return false;
        out_item = buf_.front();
        buf_.pop_back();
        
        lock.unlock();
        notfull_.notify_one();
        return true;
    }

    void stop(){
        unique_lock<mutex> lock(mtx_);
        stop_=true;
        notfull_.notify_all();
        notempty_.notify_all(); 
    }

private:
    deque<T> buf_;
    size_t cap_;
    mutex mtx_;
    condition_variable notfull_;
    condition_variable notempty_;
    bool stop_;
};

int main(){
    



    return 0;
}