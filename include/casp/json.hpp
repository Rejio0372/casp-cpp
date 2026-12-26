#pragma once
// Small self-contained JSON implementation for CASP/1.0 (C++17).
// Intentionally bounded; for untrusted input, reject invalid grammar and duplicate object keys.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace casp::json {
struct Value {
  using Array = std::vector<Value>;
  using Object = std::map<std::string, Value>;
  std::variant<std::nullptr_t, bool, double, std::string, Array, Object> data;
  Value() : data(nullptr) {}
  Value(std::nullptr_t) : data(nullptr) {}
  Value(bool x) : data(x) {}
  Value(double x) : data(x) { if (!std::isfinite(x)) throw std::runtime_error("nonfinite number"); }
  Value(int x) : data(static_cast<double>(x)) {}
  Value(std::string x) : data(std::move(x)) {}
  Value(const char *x) : data(std::string(x)) {}
  Value(Array x) : data(std::move(x)) {}
  Value(Object x) : data(std::move(x)) {}
  bool is_null() const { return std::holds_alternative<std::nullptr_t>(data); }
  bool is_bool() const { return std::holds_alternative<bool>(data); }
  bool is_number() const { return std::holds_alternative<double>(data); }
  bool is_string() const { return std::holds_alternative<std::string>(data); }
  bool is_array() const { return std::holds_alternative<Array>(data); }
  bool is_object() const { return std::holds_alternative<Object>(data); }
  const Object &object() const { if (!is_object()) throw std::runtime_error("expected JSON object"); return std::get<Object>(data); }
  const Array &array() const { if (!is_array()) throw std::runtime_error("expected JSON array"); return std::get<Array>(data); }
  const std::string &string() const { if (!is_string()) throw std::runtime_error("expected JSON string"); return std::get<std::string>(data); }
  double number() const { if (!is_number()) throw std::runtime_error("expected JSON number"); return std::get<double>(data); }
  bool boolean() const { if (!is_bool()) throw std::runtime_error("expected JSON bool"); return std::get<bool>(data); }
  const Value &at(const std::string &k) const { auto &o=object(); auto it=o.find(k); if(it==o.end()) throw std::runtime_error("missing required field: "+k); return it->second; }
  const Value *find(const std::string &k) const { auto &o=object(); auto it=o.find(k); return it==o.end()? nullptr : &it->second; }
};

class Parser {
  std::string_view s_;
  std::size_t p_ = 0;
  std::size_t depth_ = 0;
  [[noreturn]] void fail(const char *msg) const { throw std::runtime_error(std::string("JSON at byte ")+std::to_string(p_)+": "+msg); }
  void ws() { while(p_<s_.size() && (s_[p_]==' '||s_[p_]=='\n'||s_[p_]=='\r'||s_[p_]=='\t')) ++p_; }
  bool take(char c) { ws(); if(p_<s_.size() && s_[p_]==c) {++p_;return true;}return false;}
  void need(char c) { if(!take(c)) fail("unexpected character"); }
  static void append_utf8(std::string &out, std::uint32_t cp) {
    if (cp<=0x7f) out.push_back(static_cast<char>(cp));
    else if(cp<=0x7ff) {out.push_back(static_cast<char>(0xc0|(cp>>6)));out.push_back(static_cast<char>(0x80|(cp&63)));}
    else if(cp<=0xffff) {out.push_back(static_cast<char>(0xe0|(cp>>12)));out.push_back(static_cast<char>(0x80|((cp>>6)&63)));out.push_back(static_cast<char>(0x80|(cp&63)));}
    else {out.push_back(static_cast<char>(0xf0|(cp>>18)));out.push_back(static_cast<char>(0x80|((cp>>12)&63)));out.push_back(static_cast<char>(0x80|((cp>>6)&63)));out.push_back(static_cast<char>(0x80|(cp&63)));}
  }
  std::uint32_t hex4() {
    if(p_+4>s_.size()) fail("incomplete Unicode escape");
    std::uint32_t cp=0;
    for(int i=0;i<4;i++) {char c=s_[p_++];cp <<= 4;
      if(c>='0'&&c<='9')cp|=c-'0';else if(c>='a'&&c<='f')cp|=c-'a'+10;else if(c>='A'&&c<='F')cp|=c-'A'+10;else fail("invalid Unicode escape");
    }
    return cp;
  }
  std::string parse_string() {
    need('"'); std::string out;
    while(p_<s_.size()) {
      unsigned char c=static_cast<unsigned char>(s_[p_++]);
      if(c=='"') return out;
      if(c<0x20) fail("unescaped control in string");
      if(c!='\\') {out.push_back(static_cast<char>(c));continue;}
      if(p_==s_.size())fail("unterminated string escape");
      char e=s_[p_++];
      switch(e){
        case '"':out+='"';break;case '\\':out+='\\';break;case '/':out+='/';break;
        case 'b':out+='\b';break;case 'f':out+='\f';break;case 'n':out+='\n';break;
        case 'r':out+='\r';break;case 't':out+='\t';break;
        case 'u': {auto cp=hex4(); if(cp>=0xd800&&cp<=0xdbff) {
          if(p_+2>s_.size() || s_[p_]!='\\' || s_[p_+1]!='u')fail("unpaired high surrogate");
          p_+=2;auto low=hex4();if(low<0xdc00||low>0xdfff)fail("invalid low surrogate");
          cp=0x10000+((cp-0xd800)<<10)+(low-0xdc00);
        } else if(cp>=0xdc00&&cp<=0xdfff)fail("unpaired low surrogate");
          append_utf8(out,cp);break;
        }
        default:fail("invalid escape sequence");
      }
    }
    fail("unterminated string");
  }
  Value parse_number() {
    auto start=p_;
    if(s_[p_]=='-')++p_;
    if(p_==s_.size())fail("incomplete number");
    if(s_[p_]=='0')++p_;
    else { if(s_[p_]<'1'||s_[p_]>'9')fail("invalid number"); while(p_<s_.size()&&s_[p_]>='0'&&s_[p_]<='9')++p_; }
    if(p_<s_.size()&&s_[p_]=='.') {
      ++p_;if(p_==s_.size()||s_[p_]<'0'||s_[p_]>'9')fail("invalid fractional number");
      while(p_<s_.size()&&s_[p_]>='0'&&s_[p_]<='9')++p_;
    }
    if(p_<s_.size()&&(s_[p_]=='e'||s_[p_]=='E')) {
      ++p_;if(p_<s_.size()&&(s_[p_]=='+'||s_[p_]=='-'))++p_;
      if(p_==s_.size()||s_[p_]<'0'||s_[p_]>'9')fail("invalid exponent");
      while(p_<s_.size()&&s_[p_]>='0'&&s_[p_]<='9')++p_;
    }
    double n=0;auto res=std::from_chars(s_.data()+start,s_.data()+p_,n,std::chars_format::general);
    if(res.ec!=std::errc{} || res.ptr!=s_.data()+p_ || !std::isfinite(n))fail("number out of range");
    return n;
  }
  Value parse_value() {
    ws();if(p_==s_.size())fail("expected value");
    if(depth_++>=64)fail("nesting limit exceeded");
    Value v;char c=s_[p_];
    if(c=='{'){
      ++p_;Value::Object o;ws();
      if(!take('}')){do {ws();if(p_==s_.size()||s_[p_]!='"')fail("expected object key");
        auto k=parse_string();need(':');Value val=parse_value();
        if(!o.emplace(std::move(k),std::move(val)).second)fail("duplicate object key");
        if(take('}')) break;
        need(',');
      }while(true);
      }v=std::move(o);
    } else if(c=='['){
      ++p_;Value::Array a;if(!take(']')){do {a.push_back(parse_value());if(take(']'))break;need(',');}while(true);}v=std::move(a);
    } else if(c=='"')v=parse_string();
    else if(c=='-'||(c>='0'&&c<='9'))v=parse_number();
    else {
      auto literal=[this](std::string_view x){if(s_.substr(p_,x.size())!=x)fail("invalid literal");p_+=x.size();};
      if(c=='t'){literal("true");v=true;}else if(c=='f'){literal("false");v=false;}else if(c=='n'){literal("null");v=nullptr;}
      else fail("unexpected token");
    }
    --depth_;return v;
  }
public:
  explicit Parser(std::string_view s):s_(s){if(s.size()>8*1024*1024)throw std::runtime_error("JSON input exceeds 8 MiB");}
  Value parse(){auto v=parse_value();ws();if(p_!=s_.size())fail("trailing data");return v;}
};
inline Value parse(std::string_view s){return Parser(s).parse();}

inline void escape_to(std::string &out, std::string_view s) {
  static const char *hex="0123456789abcdef";out+='"';
  for(unsigned char c:s){switch(c){case '"':out+="\\\"";break;case '\\':out+="\\\\";break;case '\n':out+="\\n";break;case '\r':out+="\\r";break;case '\t':out+="\\t";break;
    default: if(c<0x20){out+="\\u00";out+=hex[c>>4];out+=hex[c&15];}else out+=static_cast<char>(c);}}
  out+='"';
}
inline void dump_to(std::string &out,const Value &v){
  if(v.is_null())out+="null";
  else if(v.is_bool())out+=v.boolean()?"true":"false";
  else if(v.is_number()){
    char buf[64];auto n=v.number();auto r=std::to_chars(buf,buf+sizeof(buf),n,std::chars_format::general);
    if(r.ec!=std::errc{}) throw std::runtime_error("failed to serialize number");
    out.append(buf,r.ptr);
  } else if(v.is_string())escape_to(out,v.string());
  else if(v.is_array()){
    out+='[';bool first=true;for(auto &x:v.array()){if(!first)out+=',';first=false;dump_to(out,x);}out+=']';
  } else {
    out+='{';bool first=true;for(auto &[k,x]:v.object()){if(!first)out+=',';first=false;escape_to(out,k);out+=':';dump_to(out,x);}out+='}';
  }
}
inline std::string dump(const Value &v){std::string out;dump_to(out,v);return out;}
inline Value::Object obj(std::initializer_list<std::pair<const std::string,Value>> init){return Value::Object(init);}
inline Value::Array arr(std::initializer_list<Value> init){return Value::Array(init);}
} // namespace casp::json
