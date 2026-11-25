#include <iostream>
#include <vector>
#include <string>
#include <algorithm>
#include <chrono>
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

string s=string(100,'a');
int n=100000;

vector<string> data(){
    vector<string> v;
    for(int i=0;i<n;i++){
        v.push_back(s+to_string(i));
    }
    return v;
}

void move_demo(const vector<string>& source){
    vector<string> dq;
    auto start=chrono::steady_clock::now();
    for(int i=0;i<n;i++){
        string str=source[i];
        dq.push_back(move(str));
    }
    auto end=chrono::steady_clock::now();
    cout<<"move time: "<<chrono::duration_cast<chrono::milliseconds>(end-start).count()<<" ms"<<endl;
}

void copy_demo(const vector<string>& source){
    vector<string> dq;
    auto start=chrono::steady_clock::now();
    for(int i=0;i<n;i++){
        string str=source[i];
        dq.push_back(str);
    }
    auto end=chrono::steady_clock::now();
    cout<<"copy time: "<<chrono::duration_cast<chrono::milliseconds>(end-start).count()<<" ms"<<endl;
}

int main(){
    //sort_demo();
    vector<string> source=data();
    move_demo(source);
    copy_demo(source);
    return 0;
}