#include "casp/player_bridge.hpp"
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

static casp::json::Value read_json(const char* path){
  std::ifstream in(path,std::ios::binary);
  if(!in)throw std::runtime_error(std::string("cannot open: ")+path);
  std::string data((std::istreambuf_iterator<char>(in)),std::istreambuf_iterator<char>());
  return casp::json::parse(data);
}
int main(int argc,char** argv){
  if(argc!=4){
    std::cerr<<"Usage: casp-player-bridge <session.json> <observation.json> <bridge_config.json>\n";
    return 2;
  }
  try{
    auto result=casp::bridge::analyze_player_observation(
      read_json(argv[1]),read_json(argv[2]),read_json(argv[3]));
    std::cout<<casp::json::dump(result)<<'\n';
    return 0;
  }catch(const std::exception& e){
    std::cerr<<"Bridge error: "<<e.what()<<'\n';
    return 1;
  }
}
