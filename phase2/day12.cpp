#include <iostream>
#include <vector>
#include <string>
#include <algorithm>
#include <chrono>
#include <utility>
#include <deque>
using namespace std;

void sort_demo(){
    vector<string> p= {"delta", "alpha", "charlie", "bravo", "echo"};
    sort(p.begin(),p.end(),[](const string& a,const string& b){
        if(a.size()!=b.size()){
            return a.size()>b.size();
        }
        return a<b;
    });
    for(const auto&s : p){
        cout<<s<<endl;
    }
}

int n=100000;

vector<string> data(){
    vector<string> v;
    v.reserve(n);
    string s=string(100,'a');
    for(int i=0;i<n;i++){
        v.push_back(s+to_string(i));
    }
    return v;
}

void move_demo(vector<string>& source){
    deque<string> dq;
    auto start=chrono::steady_clock::now();
    for(int i=0;i<n;i++){
        dq.push_back(move(source[i]));
    }
    auto end=chrono::steady_clock::now();
    cout << "size=" << dq.size() << endl;
    cout<<"move time: "<<chrono::duration_cast<chrono::microseconds>(end-start).count()<<" ms"<<endl;
}

void copy_demo(const vector<string>& source){
    deque<string> dq;
    auto start=chrono::steady_clock::now();
    for(int i=0;i<n;i++){
        dq.push_back(source[i]);    
    }
    auto end=chrono::steady_clock::now();
    cout << "size=" << dq.size() << endl;
    cout<<"copy time: "<<chrono::duration_cast<chrono::microseconds>(end-start).count()<<" ms"<<endl;
}

int main(){
    //sort_demo();
    vector<string> source1=data();
    vector<string> source2=data();
    //move_demo(source1);
    copy_demo(source2);
    move_demo(source1);
    return 0;
}