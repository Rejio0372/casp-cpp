#include "casp/core.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
int main(int argc,char**argv){
  if(argc!=2){std::cerr<<"Usage: casp-analyze <request.json>\n";return 2;}
  try{
    std::ifstream in(argv[1],std::ios::binary);if(!in)throw std::runtime_error("cannot open input");
    std::string data((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
    auto input=casp::json::parse(data);auto result=casp::analyze(input);
    std::cout<<casp::json::dump(result)<<'\n';return 0;
  }catch(const std::exception&e){
    std::cerr<<"CASP error: "<<e.what()<<'\n';return 1;
  }
}
