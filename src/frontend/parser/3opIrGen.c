#include "3opIrGen.h"
#include <stdint.h>
#include <stdlib.h>
#include "../../tester/testGen.h"

/*
descend to bottom left fo ast, parsing along the way.
for each node, attempt to transform into 3ac. if theres children linearize them first left to right
if a child is another operator or something and u need it for an argument, use most recent vReg.
*/

#define nullSymbol ((symbol){.type = invalidSymbol, .vReg = -1})

uint32_t numQuads, numLabels; arena quadPool;

const char* op_names[] = {
    [ADD] = "ADD", [SUB] = "SUB", [NEG] = "NEG", [MUL] = "MUL", [DIV] = "DIV", 
	[AND] = "AND", [NOT] = "NOT", [OR] = "OR", [XOR] = "XOR",
    [LOAD] = "LOAD", [STORE] = "STORE", [STACK] = "STACK", [GLOBAL] = "GLOBAL", [MOV] = "MOV", [LOADIMM] = "LOADIMM", [CMP] = "CMP", 
	[JMP] = "JMP_LBL", [JMPABS] = "JMP", [JMPCND] = "JMPCND_LBL", [SETLABEL] = "SETLABEL", [READFLAGS] = "READFLAGS",
    [CALL] = "CALL", [ARG] = "ARG", [FNCDEF] = "FNCDEF", [RET] = "RET", [ALIGN] = "ALIGN", [REF] = "REF", [DEREF] = "DEREF", [REF_O]= "REF_OFF", [DEREF_O] = "DEREF_OFF", 
	[PUSH] = "PUSH", [POP] = "POP", [LABEL_MAP] = "<DATA>LABEL_MAP", [WRITE_LABEL] = "WRITE"
};

const char* flag_names[] = {
	[flagEq] = "EQ", [flagGt] = "GT", [flagGe] = "GE", [flagLt] = "LT", [flagLe] = "LE", [flagNe] = "NE"
};

const char* typeNames[] = {
	[vregInt] = "INT", [vregChar] = "CHAR", [vregStruct] = "STRUCT", [vregLiteral] = "LITERAL"
};

void printType(const varType v){
	if(v.ptrDepth) printfD("PTR_"); printfD("%s", typeNames[v.type]);
	if(v.ptrDepth) printfD("_depth{%d}", v.ptrDepth);
}

void printSymbol(symbol s) {
    switch (s.type) {
        case physical:
            if (s.vReg == 31) printfD("sp");
            else if (s.vReg == 30) printfD("lr");
            else if (s.vReg == 29) printfD("fp");
            else printfD("x%d", s.vReg);
            break;
		case refSymbol: printfD("REF[v%d]", s.vReg); break;
		case defaultSymbol: if(s.physicalReg) goto printPhysical; printfD("v%d", s.vReg); break;
        case local: if(s.physicalReg) goto printPhysical; printfD("loc_id(%d)_", s.vReg); printType(s.vType); goto dop;
		case member: if(s.physicalReg) goto printPhysical; printfD("member_id(%d)_", s.vReg); printType(s.vType); goto dop;
		case memberStatic: if(s.physicalReg) goto printPhysical; printfD("memberStatic_id(%d)_", s.vReg); printType(s.vType); goto dop;
        case global: if(s.physicalReg) goto printPhysical; printfD("global_id(%d)_", s.vReg); printType(s.vType); goto dop;
		case temp: if(s.physicalReg) goto printPhysical; printfD("temp_id(%d)_", s.vReg); printType(s.vType); goto dop;
        case arg: if(s.physicalReg) goto printPhysical; printfD("arg_%d_", s.vReg); printType(s.vType); goto dop;
		printPhysical:
		printfD("x%d", s.physicalReg-1); break;
		dop:
		if(s.vType.szArr) printfD("[%d]", s.vType.szArr);
		break;
        case literalSymbol: printfD("#%d", s.vReg); break;
        case strSymbol: printfD("%.*s", s.vType.name.len, s.vType.name.str); break;
		case label: printfD("label_%d", s.vReg); break;
		case flag: printfD("f_%s", flag_names[s.vReg]); break;
        case invalidSymbol: printfD("???"); break;
    }
}

void printQuad(quad q) {
	if(q.skippable) return;
    switch (q.op) {
        case ADD: case SUB: case MUL: case DIV: case AND: case OR: case XOR:
            printSymbol(q.o1); printfD(" = "); printSymbol(q.o2); printfD(" %s ", op_names[q.op]); printSymbol(q.o3);
            break;
        case MOV: case LABEL_MAP:
            printSymbol(q.o1); printfD(" = %s ", op_names[q.op]); printSymbol(q.o2);
            break;
		case LOAD: case LOADIMM:
			printSymbol(q.o1); printfD(" = %s ", op_names[q.op]); if(q.o3.type) printfD("["); printSymbol(q.o2);
			if(q.o3.type){printfD(" + "); printSymbol(q.o3); printfD("]");}
            break;
        case STORE:
            printfD("STORE "); printSymbol(q.o2); printfD(" -> "); 
			if(q.o1.type) printfD("["); printSymbol(q.o3); if(q.o1.type){printfD(" + "); printSymbol(q.o1); printfD("]");}
            break;
        case JMPCND: printfD("IF "); printSymbol(q.o2); printfD(" JMP label_%d", q.o1.vReg); break;
        case CMP: printfD("CMP "); printSymbol(q.o1); printfD(", "); printSymbol(q.o2); break;
		case SETLABEL: printSymbol(q.o1); printfD(":"); break;
		case READFLAGS: printSymbol(q.o1); printfD(" = check "); printSymbol(q.o2); break;
        case FNCDEF: printfD("\nDEF "); printSymbol(q.o1); break;
        case ALIGN: printfD(op_names[q.op]); break;
        case RET: case PUSH: case POP: case CALL: case ARG: case JMP: case JMPABS: case WRITE_LABEL: printfD("%s ", op_names[q.op]); if(q.o1.type != invalidSymbol) printSymbol(q.o1); break;
        case STACK: case GLOBAL: case NOT: case DEREF: case NEG: printSymbol(q.o1); printfD(" = %s ", op_names[q.op]); printSymbol(q.o2); break;
        case REF: if(q.o1.type){printSymbol(q.o1); printfD(" = ");} printfD("%s ", op_names[q.op]); printSymbol(q.o2); break;
		default: printfD("UNKNOWN_OP(%d)", q.op); break;
    }
    printfD("\n");
}

void emitQuad(const quad q){
	writeElement(&quadPool, &q, sizeof(quad));
	numQuads++;
}

int32_t curTempVReg;

const operation operationMap[] = {
    [opPlus] = ADD, 
    [opMinus] = SUB,
	[opNegate] = NEG,
    [opMul] = MUL, 
    [opDiv] = DIV,	
    [opReference] = REF,
    [opDereference] = DEREF,
    [opBitwiseNot] = NOT,
	[opBitwiseAnd] = AND,
	[opBitwiseOr] = OR,
	[opBitwiseXor] = XOR,
	[opLogicalNot] = NOT
}; flagEnum flags[] = {flagNe, flagLe, flagGe, flagLt, flagGt, flagEq};

flagEnum flagsR[] = {
    [flagEq] = flagNe,
    [flagNe] = flagEq,
    [flagLt] = flagGe,
    [flagGe] = flagLt,
    [flagGt] = flagLe,
    [flagLe] = flagGt
};

const flagEnum cmpFlagMap[] = {
    [opCmpEquals]   = flagNe,
    [opCmpGreater]  = flagLe,
    [opCmpLess]     = flagGe,
    [opCmpGrEq]     = flagLt,
    [opCmpLeEq]     = flagGt
};

symbol reverseFlag(symbol s){
	s.vReg = flagsR[s.vReg]; return s;
}

uint32_t* fncJmpLabels; uint32_t fncsEncountered;

#define startingVregsFrame 2048
arena frameDescriptorVregs;

int printFrameDescHelper(void* data){
	printSymbol(*((symbol*)data));
	return sizeof(symbol);
}

void initFrameDescPool(){
	frameDescriptorVregs = newArena(sizeof(symbol) * 128);
}

arena frameDescriptors; frameDescriptor* curDescriptor = NULL;

frameDescriptor* newDescriptor(){
	const frameDescriptor wr = (frameDescriptor){.stackSize = 0, .numVars = 0 , .vars = frameDescriptorVregs.pool};
	return writeElement(&frameDescriptors, &wr, sizeof(frameDescriptor));
}

frameDescriptor* getFrameDescriptor(const uint32_t id){
	return (frameDescriptor*)(frameDescriptors.pool) + id;
}
void frameVreg(symbol s){
	uint32_t idx = 0; for(symbol* sp = curDescriptor->vars; idx < curDescriptor->numVars; sp++, idx++) if(compareSymbols(s, *sp)) return;
	writeElement(&frameDescriptorVregs, &s, sizeof(symbol)); if(curDescriptor != NULL) curDescriptor->numVars++;
}

vregType mapTypes[] = {[keywordInt] = vregInt, [keywordChar] = vregChar, [keywordStruct] = vregStruct};
symbol newVReg(const varType vType){
	symbol nr;
	nr = (symbol){.type = local, .vReg = curTempVReg++, .vType = vType};
	return nr;
}

void addVReg(const symbol s){
	if(curDescriptor == NULL) return; 
	curDescriptor->numVars++;
	writeElement(&frameDescriptorVregs, &s, sizeof(symbol));
}

uint32_t getTotalVRegs(){
	return curTempVReg;
}

int32_t curStartLbl, curEndLbl;

typedef enum{rvalue, lvalue}memType;

typedef struct{
	node* n; symbol targetReg;
	bool isConditional; memType valType;
}linData;

const uint32_t typeHeirarchy[] = {[vregLiteral] = 0, [vregVoid] = 0, [vregChar] = 1, [vregInt] = 2, [vregStruct] = 3};
varType combineTypes(const varType t1, const varType t2){
	const uint32_t t1h = typeHeirarchy[t1.type] + t1.ptrDepth * 4;
	const uint32_t t2h = typeHeirarchy[t2.type] + t2.ptrDepth * 4;
	return t1h > t2h ? t1 : t2;
}

void printQuads(){
	for(uint32_t qi = 0; qi < quadPool.used/sizeof(quad); qi++){
		printQuad(((quad*)quadPool.pool)[qi]);
	}
}

arena* getQuadArena(){
	return &quadPool;
}

int evalImm(const tokenType op, const symbol o1, const symbol o2){
	switch(op){
		case opPlus: return o1.vReg + o2.vReg;
		case opMinus: return o1.vReg - o2.vReg;
		case opMul: return o1.vReg * o2.vReg;
		case opDiv: return o1.vReg / o2.vReg;
	}
}

void referenceStructMembers(const symbol targetReg, const symbol o1, const node* n){
	bool firstM = 0;
	symbol* s = (symbol*)getSymbolPool()->pool; for(uint32_t si = 0; si < getSymbolPool()->used/sizeof(symbol); si++, s++){
		if(s->vType.parentStructIn == o1.vType.structIn && s->type == member){
			if(s->vType.type == vregStruct){referenceStructMembers(nullSymbol, *s, n); continue;}
			emitQuad((quad){.op = operationMap[n->val.type], .o1 = firstM ? nullSymbol : targetReg, .o2 = *s});
			//emitQuad((quad){.op = STORE, .o1 = (symbol){.type = physical, .vReg = 31}, .o2 = *s, .o3 = (symbol){.type = refSymbol, .vReg = s->vReg}});
			if(!firstM) firstM = 1;
		}
	}
}

uint32_t addStructMembersOffset(structData* sFrame, const uint32_t parentIn, const symbol baseOff, uint32_t addOff){
	uint32_t newAddOff;
	symbol** sip = sFrame->members; for(uint32_t mi = 0; mi < sFrame->numMembers; mi++, sip++){
		// assuume targetreg is alr an accurate struct, reworked to make it work good
		symbol* si = *sip; symbol* m = getInstanceMember(parentIn, si->vType.name);
		switch(si->vType.type){
			case vregStruct: 
			addOff += addStructMembersOffset(m->vType.sData, m->vType.structIn, baseOff, addOff); break;
			default:
			emitQuad((quad){.op = LOAD, .o1 = *m, .o2 = baseOff, .o3 = (symbol){.type = literalSymbol, .vReg = addOff + si->vType.localOff}});
			newAddOff = si->vType.localOff;
			break;
		}
	} return newAddOff + addOff;
}

symbol getStructMembersOffset(const structData* sFrame, const symbol baseOff, symbol targetReg){
	addStructMembersOffset(sFrame, targetReg.vType.structIn, baseOff, 0);
	return targetReg;
}

symbol linearizeNode(const linData dat){
	symbol secondaryTarget = {0};
	node* n = dat.n; symbol targetReg = dat.targetReg; bool isConditional = dat.isConditional; memType valType = dat.valType;
	switch(n->type){
		case identifierNode:
		if(isConditional){
			emitQuad((quad){.op = CMP, .o1 = *(n->symbolData), .o2 = (symbol){.type = literalSymbol, .vReg = 0}});
			return (symbol){.type = flag, .vReg = flagEq};
		}
		else if(targetReg.vReg != -1 && targetReg.type != label){
			if(targetReg.vType.type == vregStruct){
				if(targetReg.vType.isAddr){ 
					//storeMembersToOffset();
					// store to offsets
				} else{/*copy to other vregs*/}
			}
			if(targetReg.vType.isAddr){ 
				emitQuad((quad){.op = STORE, .o3 = targetReg, .o2 = *(n->symbolData), .o1 = targetReg.type == refSymbol ? (symbol){.type = physical, .vReg = 31} : nullSymbol});
			} else{emitQuad((quad){.op = MOV, .o1 = targetReg, .o2 = *(n->symbolData)}); *(n->symbolData) = targetReg;}
		}
		return *(n->symbolData);
		case literalNode:{symbol tmpLit = (symbol){.type = literalSymbol, .vType = (varType){.type = vregLiteral}, .vReg = n->val.val};
		if(isConditional){
			emitQuad((quad){.op = CMP, .o1 = tmpLit, .o2 = (symbol){.type = literalSymbol, .vReg = 0}});
			return (symbol){.type = flag, .vReg = flagEq};
		}
		else if(targetReg.vReg != -1 && targetReg.type != label){
			if(targetReg.vType.isAddr){ 
				const symbol tmpV = newVReg(tmpLit.vType);
				emitQuad((quad){.op = MOV, .o1 = tmpV, .o2 = tmpLit});
				emitQuad((quad){.op = STORE, .o3 = targetReg, .o2 = tmpV, .o1 = targetReg.type == refSymbol ? (symbol){.type = physical, .vReg = 31} : nullSymbol});
			} else{emitQuad((quad){.op = MOV, .o1 = targetReg, .o2 = tmpLit}); *(n->symbolData) = targetReg;}
		}
		return tmpLit;
		}
		case operatorNode: {switch(n->val.type){
			case opEqual:
			symbol resultReg = linearizeNode((linData){n->firstChild, nullSymbol, 0, lvalue});
			const symbol readReg = linearizeNode((linData){n->firstChild->sibling, resultReg, 0, rvalue});
			if(isConditional){
				emitQuad((quad){.op = CMP, .o1 = resultReg, .o2 = (symbol){.type = literalSymbol, .vReg = 0}});
				return (symbol){.type = flag, .vReg = flagEq};
			}
			return resultReg;
			
			case opPlus: case opMinus: case opMul: case opDiv: case opBitwiseXor: case opBitwiseAnd: case opBitwiseOr:{
				symbol o1, o2;
				goto starto1o2;
				case opIncrement: case opDecrement: case opDPlus: case opDMinus:
				o1 = linearizeNode((linData){n->firstChild, nullSymbol, .valType = (n->val.type == opIncrement || n->val.type == opDecrement) ? lvalue : rvalue}); targetReg = o1;
				o2 = (n->val.type == opIncrement || n->val.type == opDecrement) ? linearizeNode((linData){n->firstChild->sibling, nullSymbol, 0}) : (symbol){.type = literalSymbol, .vReg = 1};
				n->val.type = (n->val.type == opIncrement || n->val.type == opDPlus) ? opPlus : opMinus;
				goto skipo1o2; starto1o2:;
				o1 = linearizeNode((linData){n->firstChild, nullSymbol, 0});
				o2 = linearizeNode((linData){n->firstChild->sibling, nullSymbol, 0});
				skipo1o2:;
				skpOtherOps:;
				if(targetReg.vType.isAddr && targetReg.type != label){secondaryTarget = targetReg; targetReg.vType.ptrDepth -= (targetReg.vType.ptrDepth != 0); targetReg = newVReg(targetReg.vType);}
				if(o1.type == literalSymbol && o2.type == literalSymbol){
					const int64_t immR = evalImm(n->val.type, o1, o2); if(targetReg.vReg == -1) return (symbol){.type = literalSymbol, .vReg = immR};
					emitQuad((quad){.op = MOV, .o1 = targetReg, .o2 = (symbol){.type = literalSymbol, .vReg = immR}});
					goto skipOriginalOp;
				}
				if(targetReg.vReg == -1 && targetReg.type != label){secondaryTarget = targetReg; targetReg.vType.ptrDepth -= (targetReg.vType.ptrDepth != 0); targetReg = newVReg(targetReg.vType);}
				targetReg.vType = combineTypes(o1.vType, o2.vType);
				emitQuad((quad){.op = operationMap[n->val.type], .o1 = targetReg, .o2 = o1, .o3 = o2});
				skipOriginalOp:;
				if(isConditional){
					emitQuad((quad){.op = CMP, .o1 = targetReg, .o2 = (symbol){.type = literalSymbol, .vReg = 0}});
					return (symbol){.type = flag, .vReg = flagEq};
				} if(secondaryTarget.vType.isAddr){ // BUGS WITH SECONDARY TARGET
					emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = targetReg});
				}
				return targetReg;
			}
			case opCmpEquals: case opCmpGreater: case opCmpLess: case opCmpGrEq: case opCmpLeEq:{
				const symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, 0});
				const symbol o2 = linearizeNode((linData){n->firstChild->sibling, nullSymbol, 0});
				emitQuad((quad){.op = CMP, .o1 = o1, .o2 = o2});
				const symbol flagSmbl = (symbol){.type = flag, .vReg = cmpFlagMap[n->val.type]};
				if(targetReg.type != label && !isConditional){
					if(targetReg.vReg == -1 || targetReg.vType.isAddr){secondaryTarget = targetReg; targetReg = newVReg((varType){.type = vregInt});}
					emitQuad((quad){.op = READFLAGS, .o1 = targetReg, .o2 = flagSmbl});
				} if(secondaryTarget.vType.isAddr){
					emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = targetReg});
				}
				return isConditional ? flagSmbl : targetReg;
			}
			case opReference:{
				symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, lvalue}); uint8_t extraStore = targetReg.vType.isAddr && targetReg.type != label;
				if((targetReg.vReg == -1 || targetReg.vType.isAddr) && targetReg.type != label){
					secondaryTarget = targetReg; targetReg = newVReg((varType){.type = vregInt});
				} if(o1.vType.type != vregStruct) goto skpStructMembers;
				referenceStructMembers(targetReg, o1, n); targetReg.vType = o1.vType;
				goto finishRef; skpStructMembers:;
				emitQuad((quad){.op = operationMap[n->val.type], .o1 = targetReg, .o2 = o1});
				//emitQuad((quad){.op = STORE, .o1 = (symbol){.type = physical, .vReg = 31}, .o2 = o1, .o3 = (symbol){.type = refSymbol, .vReg = o1.vReg}});
				frameVreg(o1); // store for later in f desc
				finishRef:;
				if(extraStore){
					emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = targetReg});
				} skpInitialStruct:;
				return targetReg;
			}
			case opAccess:{
				symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, .valType = dat.valType});
				symbol o2 = linearizeNode((linData){n->firstChild->sibling, nullSymbol, 0});
				const uint32_t parentInstanceId = o1.vType.structIn;
				if(dat.valType == lvalue && o1.vType.isAddr){
					symbol vr = newVReg((varType){.type = vregStruct, .sData = o2.vType.sData, .ptrDepth = 1});
					vr.vType.isAddr = dat.valType == lvalue;
					emitQuad((quad){.op = ADD, .o1 = vr, .o2 = o1, .o3 = (symbol){.type = literalSymbol, .vReg = getStructMemberSymbol(o1.vType.sData, o2.vType.name)->vType.localOff}});
					return vr;
				}
				return *getInstanceMember(parentInstanceId, o2.vType.name);
			}
			case opIndirectAccess:{
				symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, 0});
				symbol o2 = linearizeNode((linData){n->firstChild->sibling, nullSymbol, 0});
				const uint32_t parentInstanceId = o1.vType.structIn; symbol* memberS = getInstanceMember(parentInstanceId, o2.vType.name);
				const uint32_t memberOff = memberS->vType.localOff;
				if(valType == lvalue){
					symbol tempAddrVreg = (symbol){.type = refSymbol, .vType = memberS->vType, .vReg = memberS->vReg}; 
					tempAddrVreg.vType.isAddr = 1;
					return tempAddrVreg;
				} 
				if((targetReg.vReg == -1 || targetReg.vType.isAddr) && targetReg.type != label){
					secondaryTarget = targetReg; targetReg = newVReg(o1.vType);
					targetReg.vType = o1.vType;
				} 
				symbol tempAddr = (symbol){.type = local, .vReg = curTempVReg++, .vType = (varType){.type = vregStruct, .ptrDepth = 1}};
				emitQuad((quad){.op = ADD, .o1 = tempAddr, .o2 = tempAddr, .o3 = (symbol){.type = literalSymbol, .vType = (varType){.type = vregLiteral}, .vReg = memberOff}}); emitQuad((quad){.op = LOAD, .o1 = targetReg, .o2 = tempAddr});
				targetReg.vType.isAddr = valType == lvalue;
				return targetReg;
			}
			case opDereference:{
				symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, n->val.type == opLogicalNot ? isConditional : 0});
				if(valType == lvalue){
					o1.vType.isAddr = true;
					return o1;
				} bool extraStore = targetReg.vType.isAddr && targetReg.type != label;
				if((targetReg.vReg == -1 || targetReg.vType.isAddr) && targetReg.type != label){
					secondaryTarget = targetReg; targetReg = newVReg((varType){.type = vregInt});
				}
				emitQuad((quad){.op = LOAD, .o1 = targetReg, .o2 = o1});
				if(extraStore){
					emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = targetReg});
				}
				return targetReg;
			}
			case opBitwiseNot: case opNegate: case opLogicalNot:{
				symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, n->val.type == opLogicalNot ? isConditional : 0});
				bool extraStore = 0;
				if(n->val.type == opLogicalNot && o1.type == flag) return reverseFlag(o1);
				extraStore = targetReg.vType.isAddr && targetReg.type != label;
				if((targetReg.vReg == -1 || targetReg.vType.isAddr) && targetReg.type != label){
					secondaryTarget = targetReg; targetReg = newVReg((varType){.type = vregInt});
				}
				emitQuad((quad){.op = operationMap[n->val.type], .o1 = targetReg, .o2 = o1});
				if(extraStore){
					emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = targetReg});
				}
				return targetReg;
			}
			case squareBraceL:{
				symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, 0});
				symbol elSmbl = o1; elSmbl.vType.ptrDepth--;
				const symbol o2 = linearizeNode((linData){n->lastChild, nullSymbol, 0});
				symbol baseOffset; const uint32_t sz = getSize(elSmbl.vType); if(sz != 1){
					switch(o2.type){
						case literalSymbol: baseOffset = (symbol){.type = literalSymbol, .vReg = o2.vReg * sz}; break; 
						default: baseOffset = newVReg((varType){.type = vregInt}); 
						emitQuad((quad){.op = MUL, .o1 = baseOffset, .o2 = o2, .o3 = (symbol){.type = literalSymbol, .vReg = sz}});
					}
				} else baseOffset = o2;

				symbol elementAddr = newVReg(o1.vType);
				emitQuad((quad){.op = ADD, .o1 = elementAddr, .o2 = o1.vType.szArr ? (symbol){.type = refSymbol, .vType = o1.vType, .vReg = o1.vReg} : o1, .o3 = baseOffset});
				if(valType == lvalue){
					elementAddr.vType.isAddr = true;
					return elementAddr;
				}
				if(o1.type != global) emitQuad((quad){.op = ADD, .o1 = elementAddr, .o2 = elementAddr, .o3 = (symbol){.type = physical, .vReg = 31}});
				if(elSmbl.vType.type == vregStruct){
					if(targetReg.vReg == -1 && targetReg.type != label){
						targetReg = newVReg(o1.vType); targetReg.vType.structIn = getNewStructIndex();
						structData* sFrame = o1.vType.sData;
						addStructMembers(sFrame, targetReg.vType.structIn, 1);
						targetReg.vType.ptrDepth--;
					}
					getStructMembersOffset(elSmbl.vType.sData, elementAddr, targetReg);
				} else{
					if(targetReg.vReg == -1 && targetReg.type != label){
						targetReg = newVReg(o1.vType);
						targetReg.vType.ptrDepth--;
					}
					emitQuad((quad){.op = LOAD, .o1 = targetReg, .o2 = elementAddr, .o3 = nullSymbol});
				}
				if(secondaryTarget.vType.isAddr){
					emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = targetReg});
					return secondaryTarget;
				}
				return targetReg;
			}
			case opLogicalAnd:{
				symbol resultReg; if(!isConditional){ secondaryTarget = targetReg;
					resultReg = ((targetReg.vReg == -1 || targetReg.vType.isAddr) && targetReg.type != label) ? newVReg((varType){.type = vregInt}) : targetReg;
					emitQuad((quad){.op = MOV, .o1 = resultReg, .o2 = (symbol){.type = literalSymbol, .vReg = 0}});
				}
				const symbol o1 = linearizeNode((linData){n->firstChild, targetReg, 1});
				const symbol labelSkip = targetReg.type == label ? targetReg : (o1.type == label ? o1 : (symbol){.type = label, .vReg = numLabels++});
				if(o1.type != label) emitQuad((quad){.op = JMPCND, .o1 = labelSkip, .o2 = o1});
				const symbol o2 = linearizeNode((linData){n->firstChild->sibling, targetReg, 1});
				resultReg.vType = combineTypes(o1.vType, o2.vType);
				if(o2.type != label) emitQuad((quad){.op = JMPCND, .o1 = labelSkip, .o2 = o2});
				if(!isConditional){
					emitQuad((quad){.op = MOV, .o1 = resultReg, .o2 = (symbol){.type = literalSymbol, .vReg = 1}});
					emitQuad((quad){.op = SETLABEL, .o1 = labelSkip});
				} if(secondaryTarget.vType.isAddr){
					emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = resultReg});
				}
				return isConditional ? labelSkip : resultReg;
			}
			case opLogicalOr:{
				symbol resultReg; if(!isConditional){ secondaryTarget = targetReg;
					resultReg = ((targetReg.vReg == -1 || targetReg.vType.isAddr) && targetReg.type != label) ? newVReg((varType){.type = vregInt}) : targetReg;
					emitQuad((quad){.op = MOV, .o1 = resultReg, .o2 = (symbol){.type = literalSymbol, .vReg = 1}});
				}
				const symbol labelTrue = (symbol){.type = label, .vReg = numLabels++};
				const symbol o1 = linearizeNode((linData){n->firstChild, targetReg, 1});
				const symbol labelSkip = targetReg.type == label ? targetReg : (o1.type == label ? o1 : (symbol){.type = label, .vReg = numLabels++});
				if(o1.type != label) emitQuad((quad){.op = JMPCND, .o1 = labelTrue, reverseFlag(o1)});
				const symbol o2 = linearizeNode((linData){n->firstChild->sibling, targetReg, 1});
				if(o2.type != label) emitQuad((quad){.op = JMPCND, .o1 = labelTrue, reverseFlag(o2)});
				resultReg.vType = combineTypes(o1.vType, o2.vType);
				if(!isConditional){
					emitQuad((quad){.op = MOV, .o1 = resultReg, .o2 = (symbol){.type = literalSymbol, .vReg = 0}});
				} else emitQuad((quad){.op = JMP, .o1 = labelSkip});
				emitQuad((quad){.op = SETLABEL, .o1 = labelTrue});
				if(secondaryTarget.vType.isAddr){
					emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = resultReg});
				}
				return isConditional ? labelSkip : resultReg;
			}
			case keywordReturn:{
				if(n->firstChild == NULL) return nullSymbol;
				symbol retV = linearizeNode((linData){n->firstChild, nullSymbol, 0, rvalue});
				retV.preferredReg = 1; 
				emitQuad((quad){.op = RET, .o1 = retV});
				return retV;
			}
		}
		break;
		}
		case funcDefNode:{
			emitQuad((quad){.op = FNCDEF, .o1 = (symbol){.type = strSymbol, .vType.name = n->val}});
			curDescriptor = newDescriptor();
			fncJmpLabels[fncsEncountered++] = numQuads;
			node* cn = n->firstChild->sibling; uint32_t numArgs = 0;
			while(cn != n->lastChild && cn != NULL){
				if(numArgs < 8){
					symbol a = linearizeNode((linData){cn, nullSymbol, 0}); a.preferredReg = numArgs+1;
					emitQuad((quad){.op = MOV, .o1 = a, .o2 = (symbol){.type = physical, .vReg = numArgs, .physicalReg = numArgs+1}});
				}
				else emitQuad((quad){.op = POP, .o1 = linearizeNode((linData){cn, nullSymbol, 0})});
				numArgs++; cn = cn->sibling;
			}
			linearizeNode((linData){n->lastChild, nullSymbol, 0});
			if(((quad*)(quadPool.pool))[numQuads-1].op != RET) emitQuad((quad){.op = RET, .o1 = n->firstChild->val.type == keywordVoid ? nullSymbol : (symbol){.type = literalSymbol, .vReg = 0}});
			curDescriptor = NULL;
			return nullSymbol;
		}
		case funcCallNode:{
			node* cn = n->firstChild; uint32_t numArgs = 0;
			if(secondaryTarget.vType.isAddr){secondaryTarget = targetReg; targetReg.type = fncsEncountered ? local : global; targetReg.vReg = curTempVReg++;}
			while(cn != NULL){
				symbol ln;
				if(numArgs < 8){
					const symbol physicalSpace = (symbol){.type = temp, .vReg = curTempVReg++, .physicalReg = numArgs+1};
					ln = linearizeNode((linData){cn, physicalSpace, 0});
					ln.preferredReg = numArgs + 1;
				} else{
					ln = linearizeNode((linData){cn, nullSymbol, 0});
					emitQuad((quad){.op = PUSH, .o1 = ln});
				}
				numArgs++; if(cn == n->lastChild) break;
				cn = cn->sibling;
			}
			emitQuad((quad){.op = ALIGN});
			emitQuad((quad){.op = CALL, .o1 = (symbol){.type = strSymbol, .vType.name = n->val}});
			const symbol r0s = (symbol){.type = physical, .vReg = 0, .physicalReg = 1};
			if(targetReg.vReg != -1 || targetReg.vType.isAddr) emitQuad((quad){.op = MOV, .o1 = targetReg, .o2 = r0s});
			const symbol retReg = targetReg.vReg == -1 ? r0s : targetReg;
			if(isConditional){
				emitQuad((quad){.op = CMP, .o1 = retReg, .o2 = (symbol){.type = literal, .vReg = 0}});
				return (symbol){.type = flag, .vReg = flagEq};
			} if(secondaryTarget.vType.isAddr){
				emitQuad((quad){.op = STORE, .o1 = secondaryTarget, .o2 = targetReg});
			}
			return retReg;
		}
		case declarationNode:{
			if(n->firstChild->symbolData->vType.szArr != 0){
				const uint32_t curStackOff = curDescriptor->stackSize;
				const uint32_t allocArrSz = n->firstChild->symbolData->vType.szArr * n->firstChild->symbolData->vType.sData->totalSize;
				if(n->firstChild->symbolData->type != global) curDescriptor->stackSize += allocArrSz;
				emitQuad((quad){.op = n->firstChild->symbolData->type == global ? GLOBAL : STACK, .o1 = (symbol){.type = refSymbol, .vType = n->firstChild->symbolData->vType, .vReg = n->firstChild->symbolData->vReg}, .o2 = (symbol){.type = literalSymbol, .vReg = curStackOff}, .o2 = (symbol){.type = literalSymbol, .vReg = allocArrSz}});
			} addVReg(*(n->firstChild->symbolData));
			return *(n->firstChild->symbolData);
		}
		case castNode:{
			node* o1n = n->firstChild;
			symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, 0});
			const vregType castType = getVregType(n->val); const uint32_t depth = n->val.val;
			o1.vType.type = castType; o1.vType.ptrDepth = depth;
			if(isConditional){
				emitQuad((quad){.op = CMP, .o1 = o1, .o2 = (symbol){.type = literal, .vReg = 0}});
				return (symbol){.type = flag, .vReg = flagEq};
			}
			if(targetReg.vReg != -1) emitQuad((quad){.op = MOV, .o1 = targetReg, .o2 = o1});
			return o1;
		}
		case conditionalNode:{
			switch(n->val.type){
				case keywordIf:{
					const uint32_t lblUsed = numLabels++; const symbol sl = (symbol){.type = label, .vReg = lblUsed};
					const symbol o1 = linearizeNode((linData){n->firstChild, nullSymbol, 1});
					switch(o1.type){
						case flag: emitQuad((quad){.op = JMPCND, sl, o1}); break;
						case label: break;
					}
					linearizeNode((linData){n->firstChild->sibling, nullSymbol, 0});
					const bool isElse = n->firstChild->sibling != n->lastChild;
					uint32_t elseLbl;
					if(isElse){
						elseLbl = numLabels++;
						emitQuad((quad){.op = JMP, .o1 = (symbol){.type = label, .vReg = elseLbl}});
					}
					emitQuad((quad){.op = SETLABEL, .o1 = o1.type == label ? o1 : sl});
					if(isElse){
						linearizeNode((linData){n->firstChild->sibling->sibling, nullSymbol, 0});
						emitQuad((quad){.op = SETLABEL, .o1 = (symbol){.type = label, .vReg = elseLbl}});
					} break;
				}
				case keywordWhile:{
					const uint32_t lblLoop = numLabels++, lblInitial = numLabels++, lblBreak = numLabels++; 
					const uint32_t prevEndL = curEndLbl, prevStartL = curStartLbl; curEndLbl = lblBreak; curStartLbl = lblInitial;
					const symbol sl = (symbol){.type = label, .vReg = lblLoop};
					const symbol sf = (symbol){.type = label, .vReg = lblInitial};
					const symbol sb = (symbol){.type = label, .vReg = lblBreak};
					emitQuad((quad){.op = JMP, .o1 = sf});
					emitQuad((quad){.op = SETLABEL, .o1 = sl});
					linearizeNode((linData){n->firstChild->sibling, nullSymbol, 0});
					emitQuad((quad){.op = SETLABEL, .o1 = sf});
					const symbol o1 = reverseFlag(linearizeNode((linData){n->firstChild, sb, 1}));
					if(o1.type == flag) emitQuad((quad){.op = JMPCND, sl, o1});
					else emitQuad((quad){.op = JMP, .o1 = sl});
					emitQuad((quad){.op = SETLABEL, sb});
					curEndLbl = prevEndL; curStartLbl = prevStartL;
					break;
				}
				case keywordFor:{
					const uint32_t lblLoop = numLabels++, lblInitial = numLabels++, lblBreak = numLabels++; 
					const uint32_t prevEndL = curEndLbl, prevStartL = curStartLbl; curEndLbl = lblBreak; curStartLbl = lblInitial;
					const symbol sl = (symbol){.type = label, .vReg = lblLoop};
					const symbol sf = (symbol){.type = label, .vReg = lblInitial};
					const symbol sb = (symbol){.type = label, .vReg = lblBreak};
					linearizeNode((linData){n->firstChild, nullSymbol, 0});
					emitQuad((quad){.op = JMP, .o1 = sf});
					emitQuad((quad){.op = SETLABEL, .o1 = sl});
					linearizeNode((linData){n->firstChild->sibling->sibling->sibling, nullSymbol, 0});
					linearizeNode((linData){n->firstChild->sibling->sibling, nullSymbol, 0});
					emitQuad((quad){.op = SETLABEL, .o1 = sf});
					const symbol o1 = reverseFlag(linearizeNode((linData){n->firstChild->sibling, sb, 1}));
					if(o1.type == flag) emitQuad((quad){.op = JMPCND, sl, o1});
					else emitQuad((quad){.op = JMP, .o1 = sl});
					emitQuad((quad){.op = SETLABEL, sb});
					curEndLbl = prevEndL; curStartLbl = prevStartL;
					break;
				}
				case keywordSwitch:{
					const symbol cond = linearizeNode((linData){n->firstChild, nullSymbol, 0});
					node* cn = n->firstChild->sibling; int32_t minCase = INT_MAX, maxCase = INT_MIN, numCases = 0;
					bool isDefault = 0;
					while(cn != NULL){
						numCases++;
						if(cn->val.type == keywordDefault) isDefault = 1;
						const int32_t cc = cn->firstChild->val.val;
						if(cc < minCase) minCase = cc;
						else if(cc > maxCase) maxCase = cc;
						cn = cn->sibling;
					} cn = n->firstChild->sibling; 
					const int32_t range = maxCase - minCase; bool mapLookup = ((float)numCases / (range + 1)) >= 0.4f && range < 256;
					if(mapLookup){
						const uint32_t defaultLabel = numLabels;
						emitQuad((quad){.op = CMP, .o1 = cond, .o2 = (symbol){.type = literalSymbol, .vReg = minCase}});
						emitQuad((quad){.op = JMPCND, .o1 = (symbol){.type = label, .vReg = defaultLabel}, .o2 = (symbol){.type = flag, .vReg = flagLt}});
						emitQuad((quad){.op = CMP, .o1 = cond, .o2 = (symbol){.type = literalSymbol, .vReg = maxCase}});
						emitQuad((quad){.op = JMPCND, .o1 = (symbol){.type = label, .vReg = defaultLabel}, .o2 = (symbol){.type = flag, .vReg = flagGt}});
						symbol mapOffset = newVReg((varType){.type = vregInt, .ptrDepth = 1});
						const uint32_t startLbl = defaultLabel + 1; numLabels += numCases + !isDefault; emitQuad((quad){.op = LABEL_MAP, .o1 = mapOffset, .o2 = (symbol){.type = literalSymbol, .vReg = curDescriptor->stackSize}});
						uint32_t lid = 0; for(uint32_t lbl = minCase; lbl <= maxCase; lbl++){cn = n->firstChild->sibling; bool foundCase = 0;
							while(cn != NULL){
								if(cn->firstChild->val.val == lbl && cn->val.type != keywordDefault){
									const uint32_t nr = startLbl + (lid++); foundCase = 1;
									emitQuad((quad){.op = WRITE_LABEL, .o1 = (symbol){.type = label, .vReg = nr}, .o2 = (symbol){.type = literalSymbol, .vReg = curDescriptor->stackSize}});
									curDescriptor->stackSize += 8;
								}
								cn = cn->sibling;
							} if(!foundCase) emitQuad((quad){.op = WRITE_LABEL, .o1 = (symbol){.type = label, .vReg = defaultLabel}});
							continueFor:;
						}cn = n->firstChild->sibling;
						const symbol tempAddr = newVReg((varType){.type = vregInt});
						emitQuad((quad){.op = MUL, .o1 = tempAddr, .o2 = (symbol){.type = literalSymbol, .vReg = 8}, cond});
						emitQuad((quad){.op = ADD, .o1 = tempAddr, .o2 = tempAddr, .o3 = mapOffset});
						emitQuad((quad){.op = JMPABS, .o1 = tempAddr});
						curEndLbl = numLabels++; const uint32_t svl = curEndLbl; uint32_t offsetLbl = 0;
						while(cn != NULL){
							if(cn->val.type == keywordDefault){
								emitQuad((quad){.op = SETLABEL, .o1 = (symbol){.type = label, .vReg = defaultLabel}});
								linearizeNode((linData){cn->firstChild, nullSymbol, 0});
							}
							else{
								emitQuad((quad){.op = SETLABEL, .o1 = (symbol){.type = label, .vReg = startLbl + (offsetLbl++)}});
								linearizeNode((linData){cn->firstChild->sibling, nullSymbol, 0});
							}
							cn = cn->sibling;
						} if(!isDefault){
							emitQuad((quad){.op = SETLABEL, .o1 = (symbol){.type = label, .vReg = defaultLabel}});
						}
						emitQuad((quad){.op = SETLABEL, .o1 = (symbol){.type = label, .vReg = curEndLbl}});
						curEndLbl = svl; 
					}
					else{
						// ugly if else chains
						node* cn = n->firstChild->sibling;
						const symbol endLabel = (symbol){.type = label, .vReg = numLabels++};
						const symbol defaultLabel = (symbol){.type = label, .vReg = numLabels++};
						const uint32_t sv = curEndLbl; curEndLbl = endLabel.vReg;
						const uint32_t startLabel = numLabels;
						while(cn != NULL){
							if(cn->val.type == keywordDefault) goto endCnLoop;
							emitQuad((quad){.op = CMP, .o1 = cond, .o2 = (symbol){.type = literalSymbol, .vReg = cn->firstChild->val.val}});
							emitQuad((quad){.op = JMPCND, .o1 = numLabels++, .o2 = (symbol){.type = flag, .vReg = flagEq}});
							endCnLoop:; cn = cn->sibling;
						} emitQuad((quad){.op = JMP, .o1 = defaultLabel});
						emitQuad((quad){.op = SETLABEL, .o1 = endLabel});
						cn = n->firstChild->sibling; uint32_t offset = 0; while(cn != NULL){
							if(cn->val.type == keywordDefault){
								emitQuad((quad){.op = SETLABEL, .o1 = defaultLabel});
								linearizeNode((linData){cn->firstChild, nullSymbol, 0});
							}
							else{
								emitQuad((quad){.op = SETLABEL, .o1 = (symbol){.type = label, .vReg = startLabel + offset}});
								linearizeNode((linData){cn->firstChild->sibling, nullSymbol, 0});
								if(cn->sibling != NULL) emitQuad((quad){.op = JMP, .o1 = (symbol){.type = label, .vReg = startLabel + offset + 1}});
							} offset++;
							cn = cn->sibling;
						} curEndLbl = sv;
					}
				}
			}
			return nullSymbol;
		}
		case statementNode:{
			switch(n->val.type){
				case keywordReturn:{
					symbol r1 = n->firstChild != NULL ? linearizeNode((linData){n->firstChild, nullSymbol, 0}) : nullSymbol;
					r1.preferredReg = 1; 
					emitQuad((quad){.op = RET, .o1 = r1});
					break;
				}
				case keywordBreak:{
					emitQuad((quad){.op = JMP, .o1 = (symbol){.type = label, .vReg = curEndLbl}});
					break;
				}
				case keywordContinue:{
					emitQuad((quad){.op = JMP, .o1 = (symbol){.type = label, .vReg = curStartLbl}});
					break;
				}
			}
			return nullSymbol;
		}
		case bodyNode:{
			node* cn = n->firstChild;
			if(cn != NULL) do{
				linearizeNode((linData){cn, nullSymbol, 0});
				if(cn == n->lastChild) break;
				cn = cn->sibling;
			}while(true);
		}
		default: return nullSymbol;
	}
}

bool compareSymbols(symbol s1, symbol s2) {
    return s1.type == s2.type && s1.vReg == s2.vReg;
}
void referenceOptimizationPass(){
	uint32_t qi = 0; const uint32_t lm = quadPool.used/sizeof(quad); for(quad* q = (quad*)quadPool.pool; qi < lm; qi++, q++){
		if(q->op == REF){ (q+1)->skippable = 1;
			for(uint32_t offset = 2; offset < lm - qi; offset++){
				const quad* q2 = q + offset; if((q2->op == LOAD && compareSymbols(q2->o2, q->o1))){
					(q+1)->skippable = 0;
				}
			}
		}
	}
}

bool validType(const symbol s){
	switch(s.type){
		case defaultSymbol: case member: case local: case arg: case temp: case global: return 1;
		default: return 0;
	}
}

bool resolvableType(const symbol s){
	switch(s.type){
		case literalSymbol: case refSymbol: return 1;
	} return 0;
}

void constantFoldingPass(){
	quad* prevOp;
	uint32_t qi = 0; const uint32_t lm = quadPool.used/sizeof(quad); for(quad* q = (quad*)quadPool.pool; qi < lm; qi++, q++){
		if(qi) switch(q->op){
			case ADD: case SUB:{
				const bool isChain = compareSymbols(q->o2, prevOp->o1) ? q->o3.type == literalSymbol : (compareSymbols(q->o3, prevOp->o1) ? q->o2.type == literalSymbol : 0);
				if(prevOp->o2.type == literalSymbol || prevOp->o3.type == literalSymbol){
					symbol* newOpReg; symbol* const literalC = q->o2.type == literalSymbol ? (newOpReg = &q->o3, &q->o2) : (newOpReg = &q->o2, &q->o3);
					if(isChain){
						if((prevOp->op == ADD || prevOp->op == SUB)){
							literalC->vReg += (prevOp->op == SUB ? -1 : 1) * ((prevOp->o2.type == literalSymbol) ? (*newOpReg = prevOp->o3, prevOp->o2.vReg) : (*newOpReg = prevOp->o2, prevOp->o3.vReg));
						}else if(prevOp->o2.type == literalSymbol && prevOp->o3.type == invalidSymbol && validType(prevOp->o1)){
							const uint32_t lvc = literalC->vReg;
							*q = (quad){.op = MOV, .o1 = q->o1, .o2 = (symbol){.type = literalSymbol, .vReg = lvc + prevOp->o2.vReg}};
							break;
						}
					}if(literalC->vReg == 0){
						*q = (quad){.op = MOV, .o1 = q->o1, .o2 = *newOpReg};
					}
				}
				break;
			}
			case MUL: case DIV:{
				const bool isChain = compareSymbols(q->o2, prevOp->o1) ? q->o3.type == literalSymbol : (compareSymbols(q->o3, prevOp->o1) ? q->o2.type == literalSymbol : 0);
				if((prevOp->op == DIV || prevOp->op == MUL) && isChain && (prevOp->o2.type == literalSymbol || prevOp->o3.type == literalSymbol)){
					prevOp->skippable = 1; symbol* newOpReg; curTempVReg--;
					symbol* const literalC = q->o2.type == literalSymbol ? (newOpReg = &q->o3, &q->o2) : (newOpReg = &q->o2, &q->o3);
					literalC->vReg += (q->op != prevOp->op) * ((prevOp->o2.type == literalSymbol) ? (*newOpReg = prevOp->o3, prevOp->o2.vReg) : (*newOpReg = prevOp->o2, prevOp->o3.vReg));
					if(literalC->vReg < 0){literalC->vReg = -1 * literalC->vReg; q->op = q->op == MUL ? DIV : MUL;}
				}
				break;
			}
			case NEG:{
			}
		} prevOp = q;
	}
}

lblInd* lblInds; lblInd* lblIndsINT; uint32_t numCFGBreaks;
void generateIndexedLabels(){
	// doubly write to have one array of sorted and one for fast lookup
	lblInds = (lblInd*)allocateOnScratchpad(sizeof(lblInd) * numLabels * 2);
	lblIndsINT = lblInds; lblInds += numLabels; numCFGBreaks = 0;
	quad* q = (quad*)(quadPool.pool); for(uint32_t qi = 0; qi < quadPool.used/sizeof(quad); qi++, q++){
		const lblInd tli = (lblInd){qi, q->o1.vReg};
		if(q->op == SETLABEL){lblInds[q->o1.vReg] = tli; lblIndsINT[q->o1.vReg] = tli;}
		if(q->op == JMPCND || q->op == JMPCND || q->op == JMPABS || q->op == JMP) numCFGBreaks++; 
	}
}
uint32_t getLabelQID(const uint32_t lbl){
	return lblIndsINT[lbl].qId;
}

uint32_t getNumQuads(){return numQuads;}
lblInd* getLblInds(){return lblInds;}
uint32_t getNumLbls(){return numLabels;}
uint32_t getCFGBreaks(){return numCFGBreaks;}

#define maxQuads 4096

arena linearizeAST(const node* baseNode){
	fncJmpLabels = malloc(sizeof(uint32_t) * getNumFuncs()); numQuads = 0;
	quadPool = newArena(sizeof(quad) * maxQuads); numLabels = 0;
	initFrameDescPool(); frameDescriptors = newArena(sizeof(frameDescriptor) * 256);
	curTempVReg = getUsedVRegs(); fncsEncountered = 0;
	linearizeNode((linData){baseNode, nullSymbol, 0});
	//referenceOptimizationPass(); wrong for now
	//constantFoldingPass();
	numQuads = quadPool.used/sizeof(quad);
	generateIndexedLabels();
	return quadPool;
}