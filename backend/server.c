/*
 * ASSFB academic banking demo backend.
 * Requires SQLite3 development library. Not suitable for real banking or production.
 */
#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "Ws2_32.lib")
typedef SOCKET socket_t;
#define CLOSESOCK closesocket
#else
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
typedef int socket_t;
#define CLOSESOCK close
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>
#include <sqlite3.h>

#define PORT 8080
#define BUFSZ 65536
static sqlite3 *db;

static void sql(const char *q){ char *err=NULL; if(sqlite3_exec(db,q,NULL,NULL,&err)!=SQLITE_OK){fprintf(stderr,"SQLite: %s\n",err);sqlite3_free(err);} }
static void send_response(socket_t s,const char *status,const char *type,const char *body){
 char h[512]; snprintf(h,sizeof(h),"HTTP/1.1 %s\r\nContent-Type: %s\r\nAccess-Control-Allow-Origin: *\r\nAccess-Control-Allow-Headers: Content-Type\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\nConnection: close\r\nContent-Length: %zu\r\n\r\n",status,type,strlen(body));
#ifdef _WIN32
 send(s,h,(int)strlen(h),0);send(s,body,(int)strlen(body),0);
#else
 send(s,h,strlen(h),0);send(s,body,strlen(body),0);
#endif
}
static void json(socket_t s,int code,const char *body){send_response(s,code==200?"200 OK":code==400?"400 Bad Request":code==401?"401 Unauthorized":code==404?"404 Not Found":"500 Internal Server Error","application/json",body);}
static void getstr(const char *j,const char *key,char *out,size_t n){
 char k[100];snprintf(k,sizeof(k),"\"%s\"",key);const char*p=strstr(j,k);out[0]=0;if(!p)return;p=strchr(p,':');if(!p)return;p++;while(*p&&isspace((unsigned char)*p))p++;
 if(*p=='"'){p++;size_t i=0;while(*p&&*p!='"'&&i<n-1)out[i++]=*p++;out[i]=0;}
 else{size_t i=0;while(*p&&*p!=','&&*p!='}'&&!isspace((unsigned char)*p)&&i<n-1)out[i++]=*p++;out[i]=0;}
}
static double getnum(const char*j,const char*k){char b[80];getstr(j,k,b,sizeof b);return atof(b);}
static void ensure_column(const char *table,const char *column,const char *definition){
 char pragma[160]; snprintf(pragma,sizeof pragma,"PRAGMA table_info(%s)",table);
 sqlite3_stmt *st=NULL; int found=0;
 if(sqlite3_prepare_v2(db,pragma,-1,&st,0)==SQLITE_OK){
  while(sqlite3_step(st)==SQLITE_ROW){const unsigned char *name=sqlite3_column_text(st,1);if(name&&!strcmp((const char*)name,column)){found=1;break;}}
 }
 sqlite3_finalize(st);
 if(!found){char q[300];snprintf(q,sizeof q,"ALTER TABLE %s ADD COLUMN %s %s",table,column,definition);sql(q);}
}
static void init_db(void){
 sqlite3_open("assfb.db",&db);
 sql("PRAGMA foreign_keys=ON;");
 sql("CREATE TABLE IF NOT EXISTS accounts(account TEXT PRIMARY KEY,pin TEXT NOT NULL,name TEXT NOT NULL,address TEXT NOT NULL,phone TEXT,balance REAL NOT NULL DEFAULT 0,email TEXT DEFAULT '',dob TEXT DEFAULT '',account_type TEXT DEFAULT 'Savings',created_at TEXT DEFAULT CURRENT_TIMESTAMP);");
 ensure_column("accounts","email","TEXT DEFAULT ''");
 ensure_column("accounts","dob","TEXT DEFAULT ''");
 ensure_column("accounts","account_type","TEXT DEFAULT 'Savings'");
 ensure_column("accounts","created_at","TEXT DEFAULT ''");
 sql("UPDATE accounts SET created_at=CURRENT_TIMESTAMP WHERE created_at IS NULL OR created_at='';");
 sql("CREATE TABLE IF NOT EXISTS transactions(id INTEGER PRIMARY KEY AUTOINCREMENT,account TEXT NOT NULL,type TEXT NOT NULL,details TEXT,amount REAL NOT NULL,created_at TEXT DEFAULT CURRENT_TIMESTAMP);");
 sql("CREATE TABLE IF NOT EXISTS admin(id INTEGER PRIMARY KEY CHECK(id=1),pin TEXT,name TEXT,address TEXT,position TEXT,bank_name TEXT);");
 sql("INSERT OR IGNORE INTO accounts VALUES('10010001','1234','Rahul Sharma','12 Park Street, Kolkata','9876543210',25000.00);");
 sql("INSERT OR IGNORE INTO accounts VALUES('10010002','2222','Priya Das','Salt Lake, Kolkata','9876501234',18000.00);");
 sql("INSERT OR IGNORE INTO admin VALUES(1,'9999','ASSFB Administrator','Head Office, Kolkata','Branch Manager','ASSFB');");
}
static void add_tx(const char*a,const char*t,const char*d,double amt){sqlite3_stmt*st;sqlite3_prepare_v2(db,"INSERT INTO transactions(account,type,details,amount) VALUES(?,?,?,?)",-1,&st,0);sqlite3_bind_text(st,1,a,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,2,t,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,3,d,-1,SQLITE_TRANSIENT);sqlite3_bind_double(st,4,amt);sqlite3_step(st);sqlite3_finalize(st);}
static void route(socket_t s,char *method,char *path,char *body){
 if(!strcmp(method,"OPTIONS")){json(s,200,"{}");return;}
 if(!strcmp(path,"/api/login")&&!strcmp(method,"POST")){
  char a[100],p[100],admin[20];getstr(body,"account",a,sizeof a);getstr(body,"pin",p,sizeof p);getstr(body,"admin",admin,sizeof admin);
  if(!strcmp(admin,"true")){sqlite3_stmt*st;sqlite3_prepare_v2(db,"SELECT pin FROM admin WHERE id=1",-1,&st,0);int ok=sqlite3_step(st)==SQLITE_ROW&&!strcmp((const char*)sqlite3_column_text(st,0),p);sqlite3_finalize(st);if(ok)json(s,200,"{\"role\":\"admin\"}");else json(s,401,"{\"error\":\"Invalid administrator ID or PIN\"}");}
  else{sqlite3_stmt*st;sqlite3_prepare_v2(db,"SELECT account FROM accounts WHERE account=? AND pin=?",-1,&st,0);sqlite3_bind_text(st,1,a,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,2,p,-1,SQLITE_TRANSIENT);int ok=sqlite3_step(st)==SQLITE_ROW;sqlite3_finalize(st);if(ok){char out[256];snprintf(out,sizeof out,"{\"role\":\"customer\",\"account\":\"%s\"}",a);json(s,200,out);}else json(s,401,"{\"error\":\"Invalid account number or PIN\"}");}return;
 }
 if(!strncmp(path,"/api/account?",13)){
  char*a=strstr(path,"account=");if(!a){json(s,400,"{\"error\":\"Missing account\"}");return;}a+=8;char acct[100];snprintf(acct,sizeof acct,"%s",a);char*amp=strchr(acct,'&');if(amp)*amp=0;
  sqlite3_stmt*st;sqlite3_prepare_v2(db,"SELECT name,balance,address,phone,email,dob,account_type,created_at FROM accounts WHERE account=?",-1,&st,0);sqlite3_bind_text(st,1,acct,-1,SQLITE_TRANSIENT);
  if(sqlite3_step(st)==SQLITE_ROW){char out[1800];snprintf(out,sizeof out,"{\"account\":\"%s\",\"name\":\"%s\",\"balance\":%.2f,\"address\":\"%s\",\"phone\":\"%s\",\"email\":\"%s\",\"dob\":\"%s\",\"account_type\":\"%s\",\"created_at\":\"%s\"}",acct,sqlite3_column_text(st,0),sqlite3_column_double(st,1),sqlite3_column_text(st,2),sqlite3_column_text(st,3)?(const char*)sqlite3_column_text(st,3):"",sqlite3_column_text(st,4)?(const char*)sqlite3_column_text(st,4):"",sqlite3_column_text(st,5)?(const char*)sqlite3_column_text(st,5):"",sqlite3_column_text(st,6)?(const char*)sqlite3_column_text(st,6):" Savings",sqlite3_column_text(st,7)?(const char*)sqlite3_column_text(st,7):"");json(s,200,out);}else json(s,404,"{\"error\":\"Account not found\"}");sqlite3_finalize(st);return;
 }
 if(!strncmp(path,"/api/transactions?",18)){
  char*a=strstr(path,"account=");char acct[100]="";if(a)snprintf(acct,sizeof acct,"%s",a+8);sqlite3_stmt*st;sqlite3_prepare_v2(db,"SELECT type,details,amount,created_at FROM transactions WHERE account=? ORDER BY id DESC LIMIT 30",-1,&st,0);sqlite3_bind_text(st,1,acct,-1,SQLITE_TRANSIENT);
  char out[24000]="{\"transactions\":[";int first=1;while(sqlite3_step(st)==SQLITE_ROW){char item[700];snprintf(item,sizeof item,"%s{\"type\":\"%s\",\"details\":\"%s\",\"amount\":%.2f,\"created_at\":\"%s\"}",first?"":",",sqlite3_column_text(st,0),sqlite3_column_text(st,1)?(const char*)sqlite3_column_text(st,1):"",sqlite3_column_double(st,2),sqlite3_column_text(st,3));strncat(out,item,sizeof(out)-strlen(out)-1);first=0;}strncat(out,"]}",sizeof(out)-strlen(out)-1);sqlite3_finalize(st);json(s,200,out);return;
 }
 if(!strcmp(path,"/api/transaction")&&!strcmp(method,"POST")){
  char a[100],type[40],to[100];getstr(body,"account",a,sizeof a);getstr(body,"type",type,sizeof type);getstr(body,"to_account",to,sizeof to);double amount=getnum(body,"amount");
  if(amount<=0||amount>10000000){json(s,400,"{\"error\":\"Enter a valid amount\"}");return;}
  sqlite3_exec(db,"BEGIN IMMEDIATE",0,0,0);sqlite3_stmt*st;sqlite3_prepare_v2(db,"SELECT balance FROM accounts WHERE account=?",-1,&st,0);sqlite3_bind_text(st,1,a,-1,SQLITE_TRANSIENT);double bal=-1;if(sqlite3_step(st)==SQLITE_ROW)bal=sqlite3_column_double(st,0);sqlite3_finalize(st);
  if(bal<0){sql("ROLLBACK");json(s,404,"{\"error\":\"Account not found\"}");return;}
  if((!strcmp(type,"withdraw")||!strcmp(type,"transfer"))&&bal<amount){sql("ROLLBACK");json(s,400,"{\"error\":\"Insufficient balance\"}");return;}
  if(!strcmp(type,"deposit")){sqlite3_prepare_v2(db,"UPDATE accounts SET balance=balance+? WHERE account=?",-1,&st,0);sqlite3_bind_double(st,1,amount);sqlite3_bind_text(st,2,a,-1,SQLITE_TRANSIENT);sqlite3_step(st);sqlite3_finalize(st);add_tx(a,"Deposit","Cash deposit",amount);}
  else if(!strcmp(type,"withdraw")){sqlite3_prepare_v2(db,"UPDATE accounts SET balance=balance-? WHERE account=?",-1,&st,0);sqlite3_bind_double(st,1,amount);sqlite3_bind_text(st,2,a,-1,SQLITE_TRANSIENT);sqlite3_step(st);sqlite3_finalize(st);add_tx(a,"Withdrawal","Cash withdrawal",-amount);}
  else if(!strcmp(type,"transfer")){sqlite3_prepare_v2(db,"SELECT 1 FROM accounts WHERE account=?",-1,&st,0);sqlite3_bind_text(st,1,to,-1,SQLITE_TRANSIENT);int exists=sqlite3_step(st)==SQLITE_ROW;sqlite3_finalize(st);if(!exists||!strcmp(a,to)){sql("ROLLBACK");json(s,400,"{\"error\":\"Invalid beneficiary account\"}");return;}
   sqlite3_prepare_v2(db,"UPDATE accounts SET balance=balance-? WHERE account=?",-1,&st,0);sqlite3_bind_double(st,1,amount);sqlite3_bind_text(st,2,a,-1,SQLITE_TRANSIENT);sqlite3_step(st);sqlite3_finalize(st);
   sqlite3_prepare_v2(db,"UPDATE accounts SET balance=balance+? WHERE account=?",-1,&st,0);sqlite3_bind_double(st,1,amount);sqlite3_bind_text(st,2,to,-1,SQLITE_TRANSIENT);sqlite3_step(st);sqlite3_finalize(st);
   char desc[180];snprintf(desc,sizeof desc,"Transfer to %s",to);add_tx(a,"Transfer",desc,-amount);snprintf(desc,sizeof desc,"Transfer from %s",a);add_tx(to,"Transfer",desc,amount);
  }else{sql("ROLLBACK");json(s,400,"{\"error\":\"Unknown transaction type\"}");return;}
  sql("COMMIT");json(s,200,"{\"message\":\"Transaction completed successfully\"}");return;
 }

 if(!strncmp(path,"/api/beneficiary?",17)){
  char*a=strstr(path,"account=");char acct[100]="";if(a)snprintf(acct,sizeof acct,"%s",a+8);
  sqlite3_stmt*st;sqlite3_prepare_v2(db,"SELECT account,name FROM accounts WHERE account=?",-1,&st,0);
  sqlite3_bind_text(st,1,acct,-1,SQLITE_TRANSIENT);
  if(sqlite3_step(st)==SQLITE_ROW){char out[500];snprintf(out,sizeof out,"{\"account\":\"%s\",\"name\":\"%s\"}",sqlite3_column_text(st,0),sqlite3_column_text(st,1));json(s,200,out);}
  else json(s,404,"{\"error\":\"Beneficiary account not found\"}");
  sqlite3_finalize(st);return;
 }
 if(!strcmp(path,"/api/customer/profile")&&!strcmp(method,"POST")){
  char a[100],ph[80],em[180];getstr(body,"account",a,sizeof a);getstr(body,"phone",ph,sizeof ph);getstr(body,"email",em,sizeof em);
  if(!a[0]||(!ph[0]&&!em[0])){json(s,400,"{\"error\":\"Enter a mobile number or email address\"}");return;}
  sqlite3_stmt*st;sqlite3_prepare_v2(db,"UPDATE accounts SET phone=?,email=? WHERE account=?",-1,&st,0);
  sqlite3_bind_text(st,1,ph,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,2,em,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,3,a,-1,SQLITE_TRANSIENT);
  sqlite3_step(st);int changes=sqlite3_changes(db);sqlite3_finalize(st);
  if(changes)json(s,200,"{\"message\":\"Contact details updated. Demo verification accepted.\"}");
  else json(s,404,"{\"error\":\"Account not found or no changes made\"}");return;
 }
 if(!strcmp(path,"/api/customer/change-pin")&&!strcmp(method,"POST")){
  char a[100],oldp[30],newp[30];getstr(body,"account",a,sizeof a);getstr(body,"old_pin",oldp,sizeof oldp);getstr(body,"new_pin",newp,sizeof newp);
  if(strlen(newp)!=4){json(s,400,"{\"error\":\"New PIN must be exactly 4 digits\"}");return;}
  for(int i=0;i<4;i++)if(!isdigit((unsigned char)newp[i])){json(s,400,"{\"error\":\"PIN must contain 4 digits\"}");return;}
  sqlite3_stmt*st;sqlite3_prepare_v2(db,"UPDATE accounts SET pin=? WHERE account=? AND pin=?",-1,&st,0);
  sqlite3_bind_text(st,1,newp,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,2,a,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,3,oldp,-1,SQLITE_TRANSIENT);
  sqlite3_step(st);int changes=sqlite3_changes(db);sqlite3_finalize(st);
  if(changes)json(s,200,"{\"message\":\"ATM PIN changed successfully\"}");
  else json(s,401,"{\"error\":\"Current PIN is incorrect\"}");return;
 }
 if(!strcmp(path,"/api/admin/accounts")){
  sqlite3_stmt*st;sqlite3_prepare_v2(db,"SELECT account,name,address,phone,email,dob,account_type,balance FROM accounts ORDER BY account",-1,&st,0);
  char out[30000]="{\"accounts\":[";int first=1;
  while(sqlite3_step(st)==SQLITE_ROW){
   char item[1600];
   snprintf(item,sizeof item,"%s{\"account\":\"%s\",\"name\":\"%s\",\"address\":\"%s\",\"phone\":\"%s\",\"email\":\"%s\",\"dob\":\"%s\",\"account_type\":\"%s\",\"balance\":%.2f}",
    first?"":",",sqlite3_column_text(st,0),sqlite3_column_text(st,1),sqlite3_column_text(st,2),
    sqlite3_column_text(st,3)?(const char*)sqlite3_column_text(st,3):"",
    sqlite3_column_text(st,4)?(const char*)sqlite3_column_text(st,4):"",
    sqlite3_column_text(st,5)?(const char*)sqlite3_column_text(st,5):"",
    sqlite3_column_text(st,6)?(const char*)sqlite3_column_text(st,6):"Savings",
    sqlite3_column_double(st,7));
   strncat(out,item,sizeof(out)-strlen(out)-1);first=0;
  }
  strncat(out,"]}",sizeof(out)-strlen(out)-1);sqlite3_finalize(st);json(s,200,out);return;
 }
 if(!strcmp(path,"/api/admin/create-account")&&!strcmp(method,"POST")){
  char a[100],pin[30],n[200],ad[300],ph[80],em[180],dob[40],kind[60];
  getstr(body,"account",a,sizeof a);getstr(body,"pin",pin,sizeof pin);getstr(body,"name",n,sizeof n);
  getstr(body,"address",ad,sizeof ad);getstr(body,"phone",ph,sizeof ph);getstr(body,"email",em,sizeof em);
  getstr(body,"dob",dob,sizeof dob);getstr(body,"account_type",kind,sizeof kind);
  if(!a[0]||strlen(pin)!=4||!n[0]||!ad[0]){json(s,400,"{\"error\":\"Account number, 4-digit PIN, name and address are required\"}");return;}
  for(int i=0;i<4;i++)if(!isdigit((unsigned char)pin[i])){json(s,400,"{\"error\":\"PIN must contain exactly 4 digits\"}");return;}
  sqlite3_stmt*st;sqlite3_prepare_v2(db,"INSERT INTO accounts(account,pin,name,address,phone,balance,email,dob,account_type) VALUES(?,?,?,?,?,0,?,?,?)",-1,&st,0);
  sqlite3_bind_text(st,1,a,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,2,pin,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,3,n,-1,SQLITE_TRANSIENT);
  sqlite3_bind_text(st,4,ad,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,5,ph,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,6,em,-1,SQLITE_TRANSIENT);
  sqlite3_bind_text(st,7,dob,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,8,kind[0]?kind:"Savings",-1,SQLITE_TRANSIENT);
  int rc=sqlite3_step(st);sqlite3_finalize(st);
  if(rc==SQLITE_DONE)json(s,200,"{\"message\":\"New account opened successfully\"}");
  else json(s,400,"{\"error\":\"Could not create account. Account number may already exist.\"}");
  return;
 }
 if(!strcmp(path,"/api/admin/profile")&&!strcmp(method,"GET")){sqlite3_stmt*st;sqlite3_prepare_v2(db,"SELECT name,address,position,bank_name FROM admin WHERE id=1",-1,&st,0);sqlite3_step(st);char out[1000];snprintf(out,sizeof out,"{\"name\":\"%s\",\"address\":\"%s\",\"position\":\"%s\",\"bank_name\":\"%s\"}",sqlite3_column_text(st,0),sqlite3_column_text(st,1),sqlite3_column_text(st,2),sqlite3_column_text(st,3));sqlite3_finalize(st);json(s,200,out);return;}
 if(!strcmp(path,"/api/admin/profile")&&!strcmp(method,"POST")){char n[200],a[300],p[150],b[100];getstr(body,"name",n,sizeof n);getstr(body,"address",a,sizeof a);getstr(body,"position",p,sizeof p);getstr(body,"bank_name",b,sizeof b);sqlite3_stmt*st;sqlite3_prepare_v2(db,"UPDATE admin SET name=?,address=?,position=?,bank_name=? WHERE id=1",-1,&st,0);sqlite3_bind_text(st,1,n,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,2,a,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,3,p,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,4,b,-1,SQLITE_TRANSIENT);sqlite3_step(st);sqlite3_finalize(st);json(s,200,"{\"message\":\"Admin and bank details updated\"}");return;}
 if(!strcmp(path,"/api/admin/update-account")&&!strcmp(method,"POST")){
  char a[100],n[200],ad[300],ph[80],pin[30],em[180],dob[40],kind[60];
  getstr(body,"account",a,sizeof a);getstr(body,"name",n,sizeof n);getstr(body,"address",ad,sizeof ad);
  getstr(body,"phone",ph,sizeof ph);getstr(body,"pin",pin,sizeof pin);getstr(body,"email",em,sizeof em);
  getstr(body,"dob",dob,sizeof dob);getstr(body,"account_type",kind,sizeof kind);
  if(!a[0]||!n[0]||!ad[0]){json(s,400,"{\"error\":\"Account number, name and address are required\"}");return;}
  sqlite3_stmt*st;
  const char*q=pin[0]?
   "UPDATE accounts SET name=?,address=?,phone=?,email=?,dob=?,account_type=?,pin=? WHERE account=?":
   "UPDATE accounts SET name=?,address=?,phone=?,email=?,dob=?,account_type=? WHERE account=?";
  sqlite3_prepare_v2(db,q,-1,&st,0);
  sqlite3_bind_text(st,1,n,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,2,ad,-1,SQLITE_TRANSIENT);
  sqlite3_bind_text(st,3,ph,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,4,em,-1,SQLITE_TRANSIENT);
  sqlite3_bind_text(st,5,dob,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,6,kind,-1,SQLITE_TRANSIENT);
  if(pin[0]){sqlite3_bind_text(st,7,pin,-1,SQLITE_TRANSIENT);sqlite3_bind_text(st,8,a,-1,SQLITE_TRANSIENT);}
  else sqlite3_bind_text(st,7,a,-1,SQLITE_TRANSIENT);
  sqlite3_step(st);int changes=sqlite3_changes(db);sqlite3_finalize(st);
  if(changes)json(s,200,"{\"message\":\"All account holder details updated\"}");
  else json(s,404,"{\"error\":\"Account not found or no changes made\"}");
  return;
 }
 json(s,404,"{\"error\":\"API route not found\"}");
}
int main(void){
 init_db();
#ifdef _WIN32
 WSADATA w;WSAStartup(MAKEWORD(2,2),&w);
#endif
 socket_t server=socket(AF_INET,SOCK_STREAM,0);int opt=1;
#ifdef _WIN32
 setsockopt(server,SOL_SOCKET,SO_REUSEADDR,(const char*)&opt,sizeof opt);
#else
 setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&opt,sizeof opt);
#endif
 struct sockaddr_in addr;memset(&addr,0,sizeof addr);addr.sin_family=AF_INET;addr.sin_addr.s_addr=INADDR_ANY;addr.sin_port=htons(PORT);
 if(bind(server,(struct sockaddr*)&addr,sizeof addr)<0||listen(server,10)<0){perror("Server start failed");return 1;}
 printf("ASSFB server running at http://localhost:%d\n",PORT);
 for(;;){socket_t client=accept(server,NULL,NULL);if(client<0)continue;char req[BUFSZ];int n=recv(client,req,sizeof(req)-1,0);if(n<=0){CLOSESOCK(client);continue;}req[n]=0;
  char method[12]="",path[512]="";sscanf(req,"%11s %511s",method,path);char*body=strstr(req,"\r\n\r\n");if(body){body+=4;route(client,method,path,body);}else json(client,400,"{\"error\":\"Bad request\"}");CLOSESOCK(client);
 }
 return 0;
}
